#include <kernel/idt.h>
#include <kernel/memory/vmm.h>
#include <kernel/serial.h>
#include <kernel/panic.h>
#include <kernel/sched.h>
#include <kernel/signal.h>
#include <abi.h>

idt_entry_t idt[IDT_SIZE];

void set_interrupt_gate(int vector, uint64_t offset, uint16_t selector, uint16_t attr)
{
    idt_entry_t *entry = &idt[vector];
    entry->offset_low = (uint16_t)(offset & 0xFFFF);
    entry->selector = selector;
    entry->ist = (uint8_t)(attr & 0x07);
    entry->type_attr = (uint8_t)((attr >> 8) & 0xFF);
    entry->offset_mid = (uint16_t)((offset >> 16) & 0xFFFF);
    entry->offset_high = (uint32_t)((offset >> 32) & 0xFFFFFFFF);
    entry->reserved = 0;
}

static void load_idt()
{
    idtr_t idtr = {
        .limit = sizeof(idt) - 1,
        .base = (uint64_t)(uintptr_t)idt,
    };
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
}

static void install_interrupt_handler(int vector, void (*handler)(void))
{
    set_interrupt_gate(vector, (uint64_t)(uintptr_t)handler, KERNEL_CODE_SEG,
                       GATE_ATTR_P | GATE_ATTR_DPL0 | GATE_TYPE_IDT);
}

/* 双故障/机器检查/NMI 这类硬件级异常：与来源特权级无关，一律停机 */
static int exception_is_fatal(int vector)
{
    switch (vector)
    {
    case 2:  /* NMI */
    case 8:  /* #DF 双故障 */
    case 18: /* #MC 机器检查 */
    case 20: /* #VC */
    case 21: /* #CP 控制保护 */
        return 1;
    default:
        return 0;
    }
}

/* 异常是否来自用户态执行：CS.RPL == 3（比看 error_code 的 U/S 位可靠，
 * 后者在 #DE/#UD 这类无错误码的向量上是无效的） */
static int frame_from_user(const exception_frame_t *frame)
{
    return (frame->cs & 3) == 3;
}

/* 用户态异常：只杀当前任务，系统其余部分继续运行。
 * 现场先打到串口（这是定位用户程序 bug 的唯一线索），再让它退出为僵尸；
 * 它持有的管道随之关闭，compositor 收到 cmd EOF 后拆窗，init 侧 wait 回收。 */
static void exception_kill_user(exception_frame_t *frame, const char *name)
{
    task_t *cur = sched_current();
    uint64_t cr2 = (frame->vector == 14) ? read_cr2() : 0;

    if (cur == NULL || cur->is_idle || cur->pgdir == NULL)
    {
        /* 声称来自用户态却找不到用户任务：状态已不可信，别硬杀 */
        panic("Exception %s vec=%d rip=0x%llx cs=0x%llx but no user task\n",
              name, (int)frame->vector, frame->rip, frame->cs);
    }

    log_failure("FAULT", "user '%s' pid=%d fault=%s vec=%u err=0x%x\n",
                sched_task_image_name(cur), cur->pid, name,
                (unsigned)frame->vector, (unsigned)frame->error_code);
    log_failure("FAULT", "  rip=0x%llx rsp=0x%llx cr2=0x%llx rflags=0x%llx\n",
                frame->rip, frame->rsp, cr2, frame->rflags);
    log_failure("FAULT",
                "  rax=0x%llx rbx=0x%llx rcx=0x%llx rdx=0x%llx\n",
                frame->rax, frame->rbx, frame->rcx, frame->rdx);
    log_failure("FAULT",
                "  rsi=0x%llx rdi=0x%llx rbp=0x%llx r8=0x%llx r9=0x%llx\n",
                frame->rsi, frame->rdi, frame->rbp, frame->r8, frame->r9);
    log_failure("FAULT", "  task killed (exit=-%d), system continues\n",
                (int)EFAULT);

    /* noreturn：置 ZOMBIE 后靠 yield 切走，本任务的内核栈随回收释放 */
    task_exit_current_signal(SIGSEGV);
}

static void exception_halt(exception_frame_t *frame, const char *name)
{
    if (!exception_is_fatal((int)frame->vector) && frame_from_user(frame))
        exception_kill_user(frame, name);
    panic("Exception %s vector=%d error=0x%x rip=0x%llx\n",
          name,
          (int)frame->vector,
          (unsigned)frame->error_code,
          frame->rip);
}

void init_idt()
{
    uint64_t handler = (uint64_t)(uintptr_t)interrupt_handler_default;

    for (int i = 0; i < IDT_SIZE; i++)
    {
        set_interrupt_gate(i, handler, KERNEL_CODE_SEG,
                           GATE_ATTR_P | GATE_ATTR_DPL0 | GATE_TYPE_IDT);
    }

    install_interrupt_handler(0, interrupt_handler_division);
    install_interrupt_handler(1, interrupt_handler_debug);
    install_interrupt_handler(2, interrupt_handler_nmi);
    install_interrupt_handler(3, interrupt_handler_breakpoint);
    install_interrupt_handler(4, interrupt_handler_overflow);
    install_interrupt_handler(5, interrupt_handler_range);
    install_interrupt_handler(6, interrupt_handler_opcode);
    install_interrupt_handler(7, interrupt_handler_device);
    install_interrupt_handler(8, interrupt_handler_double);
    install_interrupt_handler(10, interrupt_handler_tss);
    install_interrupt_handler(11, interrupt_handler_segment);
    install_interrupt_handler(12, interrupt_handler_stack);
    install_interrupt_handler(13, interrupt_handler_protection);
    install_interrupt_handler(14, interrupt_handler_page);
    install_interrupt_handler(16, interrupt_handler_fpu);
    install_interrupt_handler(17, interrupt_handler_align);
    install_interrupt_handler(18, interrupt_handler_machine);
    install_interrupt_handler(19, interrupt_handler_simd);
    install_interrupt_handler(20, interrupt_handler_virtual);
    install_interrupt_handler(21, interrupt_handler_control);
    install_interrupt_handler(32, interrupt_handler_timer);
    install_interrupt_handler(33, interrupt_handler_kbd);
    install_interrupt_handler(44, interrupt_handler_mouse);
    install_interrupt_handler(34, interrupt_handler_yield);
    install_interrupt_handler(255, interrupt_handler_spurious);

    load_idt();
}

void idt_reload()
{
    load_idt();
}

void handler_default(exception_frame_t *frame)
{
    exception_halt(frame, "default");
}

void handler_division(exception_frame_t *frame)
{
    exception_halt(frame, "division");
}

void handler_debug(exception_frame_t *frame)
{
    exception_halt(frame, "debug");
}

void handler_nmi(exception_frame_t *frame)
{
    exception_halt(frame, "nmi");
}

void handler_breakpoint(exception_frame_t *frame)
{
    exception_halt(frame, "breakpoint");
}

void handler_overflow(exception_frame_t *frame)
{
    exception_halt(frame, "overflow");
}

void handler_range(exception_frame_t *frame)
{
    exception_halt(frame, "range");
}

void handler_opcode(exception_frame_t *frame)
{
    exception_halt(frame, "opcode");
}

void handler_device(exception_frame_t *frame)
{
    exception_halt(frame, "device");
}

void handler_double(exception_frame_t *frame)
{
    exception_halt(frame, "double");
}

void handler_tss(exception_frame_t *frame)
{
    exception_halt(frame, "tss");
}

void handler_segment(exception_frame_t *frame)
{
    exception_halt(frame, "segment");
}

void handler_stack(exception_frame_t *frame)
{
    exception_halt(frame, "stack");
}

void handler_protection(exception_frame_t *frame)
{
    exception_halt(frame, "protection");
}

void handler_page(exception_frame_t *frame)
{
    uint64_t cr2 = read_cr2();

    if (vmm_handle_cow_fault(cr2, frame->error_code) == 0)
        return;
    if (vmm_handle_demand_fault(cr2, frame->error_code) == 0)
        return;
    if (vmm_handle_stack_fault(cr2, frame->error_code) == 0)
        return;
    /* 用户态无法恢复的缺页：越界、写只读页、执行不可执行页——杀该任务即可 */
    if (frame_from_user(frame))
        exception_kill_user(frame, "page");
    panic("Exception page vector=%d error=0x%x rip=0x%llx cr2=0x%llx\n",
          (int)frame->vector,
          (unsigned)frame->error_code,
          frame->rip,
          cr2);
}

void handler_fpu(exception_frame_t *frame)
{
    exception_halt(frame, "fpu");
}

void handler_align(exception_frame_t *frame)
{
    exception_halt(frame, "align");
}

void handler_machine(exception_frame_t *frame)
{
    exception_halt(frame, "machine");
}

void handler_simd(exception_frame_t *frame)
{
    exception_halt(frame, "simd");
}

void handler_virtual(exception_frame_t *frame)
{
    exception_halt(frame, "virtual");
}

void handler_control(exception_frame_t *frame)
{
    exception_halt(frame, "control");
}