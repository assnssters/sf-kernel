/* BIOS loads this sector at 0000:7c00. The kernel follows the MBR. */
.code16
.section .text
.global _start
_start:
    cli
    ljmp $0, $real
real:
    xor %ax, %ax
    mov %ax, %ss
    mov $0x7c00, %sp
    mov %ax, %ds
    mov %ax, %es
    sti
    cld
    mov %dl, drive
    mov %dl, 0x5ff0
    mov $KERNEL_SECTORS, %bp
load:
    mov $packet, %si
    mov drive, %dl
    mov $0x42, %ah
    int $0x13
    jc failed
    addw $32, packet+6
    incl packet+8
    dec %bp
    jnz load

    /* Save the firmware RAM map below the boot sector. */
    xor %ebx, %ebx
    mov $0x5004, %di
    movl $0, 0x5000
e820:
    mov $0xe820, %eax
    mov $0x534d4150, %edx
    mov $20, %ecx
    int $0x15
    jc video
    cmp $0x534d4150, %eax
    jne failed
    add $20, %di
    incl 0x5000
    cmp $0x5f00, %di
    jae video
    test %ebx, %ebx
    jnz e820
video:
    mov $0x1130, %ax
    mov $6, %bh
    int $0x10
    mov %es, %ax
    mov %ax, %ds
    mov %bp, %si
    xor %ax, %ax
    mov %ax, %es
    mov $0x6100, %di
    mov $2048, %cx
    rep movsw
    mov %ax, %ds
    mov $0x6000, %di
    mov $0x4f01, %ax
    mov $0x142, %cx
    int $0x10
    cmp $0x4f, %ax
    jne no_video
    mov $0x4f02, %ax
    mov $0x4142, %bx
    int $0x10
    cmp $0x4f, %ax
    je enter_pm
no_video:
    movl $0, 0x6028
enter_pm:
    cli
    in $0x92, %al
    or $2, %al
    out %al, $0x92
    lgdt gdt_ptr
    mov %cr0, %eax
    or $1, %eax
    mov %eax, %cr0
    ljmp $8, $protected
failed:
    mov $0x0e45, %ax
    int $0x10
    cli
    hlt
    jmp failed
.align 8
gdt:
    .quad 0, 0x00cf9a000000ffff, 0x00cf92000000ffff
gdt_ptr:
    .word 23
    .long gdt
drive: .byte 0
.align 4
packet:
    .byte 16, 0
    .word 1, 0, 0x1000
    .quad 1
.code32
protected:
    mov $16, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov $0x10000, %esi
    mov $0x100000, %edi
    mov $(KERNEL_SECTORS * 128), %ecx
    rep movsl
    mov $0x100000, %eax
    jmp *%eax
.org 446
    .byte 0x80, 0x20, 0x21, 0, 0x83, 0xfe, 0xff, 0xff
    .long 2048, 16384
    .byte 0, 0xfe, 0xff, 0xff, 0x0c, 0xfe, 0xff, 0xff
    .long 18432, 81920
.org 510
    .word 0xaa55
