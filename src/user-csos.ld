OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

SECTIONS
{
    /* User image starts above the fixed user stack page [0x40001000, 0x40002000). */
    . = 0x40002000;
    .text : { *(.text.entry) *(.text*) }
    .rodata : { *(.rodata*) }
    .eh_frame : { *(.eh_frame*) }
    .data : { *(.data*) }
    .ctors : {
        __csos_ctors_start = .;
        KEEP(*(.ctors))
        KEEP(*(SORT(.ctors.*)))
        __csos_ctors_end = .;
    }
    .init_array : {
        __csos_init_array_start = .;
        KEEP(*(.init_array))
        KEEP(*(SORT(.init_array.*)))
        __csos_init_array_end = .;
    }
    .bss : { *(COMMON) *(.bss*) }

    /DISCARD/ : { *(.note*) *(.comment*) }

    ASSERT(. < 0x80000000, "user image exceeds image window")
}
