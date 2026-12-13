OUTPUT_FORMAT(elf64-x86-64)
ENTRY(start32)
SECTIONS {
    . = 0x100000;
    .text : { KEEP(*(.start)) *(.text*) }
    .rodata ALIGN(4096) : { *(.rodata*) }
    .data ALIGN(4096) : { *(.data*) }
    .bss ALIGN(4096) (NOLOAD) : {
        __bss = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4096);
        __end = .;
    }
    ASSERT(__end <= 0x200000, "Kernel exceeds supervisor low mapping")
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
