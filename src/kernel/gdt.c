#include <kernel/tss.h>
#include <kernel/gdt.h>
#include <kernel/string.h>
#include <kernel/apic.h>

static tss64_t g_tss[GDT_TSS_MAX_CPUS];

static gdt_entry_t gdt[GDT_SIZE] = {
    {0, 0, 0, 0}};

/* 本核在 GDT 的 TSS 槽序号：描述符区已为每核预留两项（见 gdt.h）；
 * LAPIC 未映射前按 0 号槽避让（早期只有 BSP 在跑） */
static unsigned tss_cpu_index(void)
{
    if (!lapic_ready())
        return 0;
    return (unsigned)(lapic_id() & 0xFFu);
}

void set_gdt_entry(int selector, uint32_t base, uint32_t limit, uint16_t attr)
{
    if (limit > 0xFFFFF)
    {
        attr |= SEG_ATTR_G;
        limit >>= 12;
    }
    gdt_entry_t *entry = &gdt[selector >> 3];
    entry->limit_low = limit & 0xFFFF;
    entry->base_low = base & 0xFFFF;
    entry->base_middle = (base >> 16) & 0xFF;
    entry->access = attr & 0xFF;
    entry->granularity = ((attr >> 8) & 0xF0) | ((limit >> 16) & 0x0F);
    entry->base_high = (base >> 24) & 0xFF;
}

static void load_gdt()
{
    gdtr_t gdtr = {
        .limit = sizeof(gdt) - 1,
        .base = (uint64_t)(uintptr_t)gdt,
    };

    __asm__ volatile("lgdt %0" : : "m"(gdtr) : "memory");

    __asm__ volatile(
        "pushq %[cs]\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n\t"
        "1:\n\t"
        "movw %[ds], %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%ss\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        :
        : [cs] "i"((uint64_t)KERNEL_CODE_SEG), [ds] "r"((uint16_t)KERNEL_DATA_SEG)
        : "rax", "memory");
}

static void set_tss_entry(int selector, uint64_t base, uint32_t limit)
{
    gdt_entry_t *low = &gdt[selector >> 3];
    gdt_entry_t *high = &gdt[(selector >> 3) + 1];
    uint16_t attr = SEG_ATTR_P | SEG_ATTR_DPL0 | SEG_SYSTEM | SEG_TYPE_TSS;

    low->limit_low = limit & 0xFFFF;
    low->base_low = (uint16_t)(base & 0xFFFF);
    low->base_middle = (uint8_t)((base >> 16) & 0xFF);
    low->access = (uint8_t)(attr & 0xFF);
    low->granularity = (uint8_t)(((attr >> 8) & 0xF0) | ((limit >> 16) & 0x0F));
    low->base_high = (uint8_t)((base >> 24) & 0xFF);

    high->limit_low = (uint16_t)((base >> 32) & 0xFFFF);
    high->base_low = (uint16_t)((base >> 48) & 0xFFFF);
    high->base_middle = 0;
    high->access = 0;
    high->granularity = 0;
    high->base_high = 0;
}

static void load_tss()
{
    __asm__ volatile("ltr %0" : : "r"((uint16_t)TSS_SEG) : "memory");
}

void tss_set_rsp0(uint64_t rsp0)
{
    g_tss[tss_cpu_index()].rsp0 = rsp0;
}

void tss_load(void)
{
    unsigned idx = tss_cpu_index();
    uint16_t sel = (uint16_t)(TSS_SEG + idx * 16u);

    kernel_memset(&g_tss[idx], 0, sizeof(g_tss[idx]));
    g_tss[idx].iomap_base = sizeof(tss64_t);
    set_tss_entry(sel, (uint64_t)(uintptr_t)&g_tss[idx], sizeof(tss64_t) - 1);
    __asm__ volatile("ltr %0" : : "r"(sel) : "memory");
}

void init_gdt()
{
    for (int i = 0; i < GDT_SIZE; i++)
    {
        set_gdt_entry(i << 3, 0, 0, 0);
    }

    set_gdt_entry(KERNEL_CODE_SEG, 0, 0xFFFFFFFF,
                  SEG_ATTR_P | SEG_ATTR_DPL0 | SEG_NORMAL | SEG_TYPE_CODE | SEG_TYPE_RW |
                      SEG_ATTR_L | SEG_ATTR_G);

    set_gdt_entry(KERNEL_DATA_SEG, 0, 0xFFFFFFFF,
                  SEG_ATTR_P | SEG_ATTR_DPL0 | SEG_NORMAL | SEG_TYPE_DATA | SEG_TYPE_RW |
                      SEG_ATTR_G);

    set_gdt_entry(USER32_CS_SEG, 0, 0xFFFFFFFF,
                  SEG_ATTR_P | SEG_ATTR_DPL3 | SEG_NORMAL | SEG_TYPE_CODE | SEG_TYPE_RW |
                      SEG_ATTR_D | SEG_ATTR_G);

    set_gdt_entry(USER_DATA_SEG, 0, 0xFFFFFFFF,
                  SEG_ATTR_P | SEG_ATTR_DPL3 | SEG_NORMAL | SEG_TYPE_DATA | SEG_TYPE_RW |
                      SEG_ATTR_G);

    set_gdt_entry(USER_CODE_SEG, 0, 0xFFFFFFFF,
                  SEG_ATTR_P | SEG_ATTR_DPL3 | SEG_NORMAL | SEG_TYPE_CODE | SEG_TYPE_RW |
                      SEG_ATTR_L | SEG_ATTR_G);

    kernel_memset(&g_tss[0], 0, sizeof(g_tss[0]));
    g_tss[0].iomap_base = sizeof(tss64_t);
    set_tss_entry(TSS_SEG, (uint64_t)(uintptr_t)&g_tss[0], sizeof(tss64_t) - 1);

    load_gdt();
    load_tss();
}

void gdt_reload()
{
    load_gdt();
}
