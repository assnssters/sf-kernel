OUTPUT_FORMAT(elf64-littleaarch64)
ENTRY(start)
SECTIONS {
    . = 0x40080000;
    .text : { KEEP(*(.start)) *(.text*) }
    .rodata ALIGN(4096) : { *(.rodata*) }
    .archive ALIGN(4096) : { __archive = .; KEEP(*(.archive)) __archive_end = .; }
    .data ALIGN(65536) : { *(.data*) }
    .bss ALIGN(4096) (NOLOAD) : {
        __bss = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4096);
        . += 65536;
        stack_end = .;
        __end = .;
    }
    ASSERT(__end < 0x4f000000, "Image exceeds virt memory")
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
