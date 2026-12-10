#include <stdint.h>
#include <kernel/fpu.h>
#include <kernel/serial.h>
#include <kernel/string.h>

#define CR0_MP (1ULL << 1)
#define CR0_EM (1ULL << 2)
#define CR0_TS (1ULL << 3)
#define CR4_OSFXSR (1ULL << 9)
#define CR4_OSXMMEXCPT (1ULL << 10)

#define MXCSR_DEFAULT 0x1F80u /* 屏蔽所有异常，就近舍入 */

static uint8_t g_fpu_default[FPU_STATE_SIZE] __attribute__((aligned(16)));

static uint64_t read_cr0(void)
{
    uint64_t v;

    __asm__ volatile("mov %%cr0, %0" : "=r"(v));
    return v;
}

static uint64_t read_cr4(void)
{
    uint64_t v;

    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    return v;
}

void fpu_save(void *state)
{
    __asm__ volatile("fxsave %0" : "=m"(*(uint8_t(*)[FPU_STATE_SIZE])state));
}

void fpu_restore(const void *state)
{
    __asm__ volatile("fxrstor %0"
                     :
                     : "m"(*(const uint8_t(*)[FPU_STATE_SIZE])state));
}

void fpu_state_init(void *state)
{
    kernel_memcpy(state, g_fpu_default, FPU_STATE_SIZE);
}

void init_fpu(void)
{
    uint64_t cr0 = read_cr0();
    uint64_t cr4 = read_cr4();
    uint32_t mxcsr = MXCSR_DEFAULT;

    cr0 &= ~(CR0_EM | CR0_TS);
    cr0 |= CR0_MP;
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");

    cr4 |= (CR4_OSFXSR | CR4_OSXMMEXCPT);
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");

    __asm__ volatile("fninit");
    __asm__ volatile("ldmxcsr %0" : : "m"(mxcsr));
    fpu_save(g_fpu_default);

    log_success("FPU", "sse enabled cr0=0x%llx cr4=0x%llx\n",
                (unsigned long long)cr0, (unsigned long long)cr4);
}
