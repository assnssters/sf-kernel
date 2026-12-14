.section .start,"ax"
.code32
.global start32
start32:
    cld
    xor %eax, %eax
    mov $__bss, %edi
    mov $__end, %ecx
    sub %edi, %ecx
    rep stosb

    mov $(pdpt + 3), %eax
    mov %eax, boot_pml4
    mov %eax, boot_pml4+2048
    mov $pdpt, %edi
    mov $(dirs + 3), %eax
    mov $4, %ecx
1:  mov %eax, (%edi)
    add $4096, %eax
    add $8, %edi
    loop 1b
    mov $dirs, %edi
    mov $0x83, %eax
    mov $2048, %ecx
2:  mov %eax, (%edi)
    add $0x200000, %eax
    add $8, %edi
    loop 2b
    mov %cr4, %eax
    or $0x620, %eax        /* PAE, OSFXSR, OSXMMEXCPT */
    mov %eax, %cr4
    mov $boot_pml4, %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx
    rdmsr
    or $0x901, %eax        /* long mode, NX, SYSCALL */
    wrmsr
    lgdt gdtr
    mov %cr0, %eax
    and $~12, %eax
    or $0x80010002, %eax
    mov %eax, %cr0
    ljmp $8, $long_mode
.code64
long_mode:
    mov $16, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    xor %eax, %eax
    mov %ax, %fs
    mov %ax, %gs
    mov $stack_end, %rsp
    fninit
    call kernel_main
    ud2

.data
.align 16
.global gdt
gdt:
    .quad 0, 0x00af9a000000ffff, 0x00cf92000000ffff
    .quad 0x00cff2000000ffff, 0x00affa000000ffff
    .quad 0, 0
    /* Ring 3 compatibility code and a writable FS descriptor for the x86 TEB. */
    .quad 0x00cffa000000ffff, 0
    /* Firmware disk calls use 32-bit code, 16-bit code and 16-bit data. */
    .quad 0x00cf9a000000ffff, 0x00009a000000ffff, 0x000092000000ffff
gdtr: .word . - gdt - 1
      .quad gdt
.bss
.align 4096
.global boot_pml4, stack_end
boot_pml4: .skip 4096
pdpt: .skip 4096
dirs: .skip 16384
.align 16
stack: .skip 131072
stack_end:
saved_rsp: .skip 8

/* A raw image can be on any EDD drive, including USB. The caller runs on
 * the single kernel stack with interrupts off. Keep the transition below
 * 64 KiB, the firmware stack at 0x20000..0x2ffff and the DAP at 0x9000. */
.text
.global bios_disk
.set stub, 0x8000
bios_disk:
    push %rbx
    push %rbp
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp, 0x9020
    sidt 0x9030
    mov %cr3, %rax
    mov %rax, 0x9028
    mov %cr4, %rax
    mov %rax, 0x9040
    mov %cr0, %rax
    mov %rax, 0x9048
    mov $firmware, %esi
    mov $stub, %edi
    mov $(firmware_end-firmware), %ecx
    rep movsb
    pushq $72
    pushq $stub
    lretq
.code32
firmware:
    mov $16, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %cr0, %eax
    and $0x7fffffff, %eax
    mov %eax, %cr0
    mov $0xc0000080, %ecx
    rdmsr
    mov %eax, 0x9050
    and $~0x100, %eax
    wrmsr
    xor %eax, %eax
    mov %eax, %cr4
    ljmp $80, $(stub+pm16-firmware)
.code16
pm16:
    mov $88, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %cr0, %eax
    and $~1, %eax
    mov %eax, %cr0
    ljmp $0, $(stub+rm16-firmware)
rm16:
    xor %ax, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    lidt (stub+ivt-firmware)
    mov $0x2000, %ax
    mov %ax, %ss
    mov $0xfff0, %sp
    mov 0x5ff0, %dl
    mov $0x9000, %si
    mov 0x9010, %ax
    sti
    int $0x13
    cli
    cld
    mov $0, %ax
    mov %ax, %ds
    setnc 0x9012
    lgdt (stub+firmware_gdtr-firmware)
    mov %cr0, %eax
    or $1, %eax
    mov %eax, %cr0
    ljmpl $72, $(stub+pm32-firmware)
ivt: .word 1023
     .long 0
firmware_gdtr: .word gdtr-gdt-1
               .long gdt
.code32
pm32:
    mov $16, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov 0x9040, %eax
    mov %eax, %cr4
    mov 0x9028, %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx
    mov 0x9050, %eax
    xor %edx, %edx
    wrmsr
    mov 0x9048, %eax
    mov %eax, %cr0
    ljmp $8, $bios_return
firmware_end:
.code64
bios_return:
    lidt 0x9030
    mov 0x9020, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbp
    pop %rbx
    movzbl 0x9012, %eax
    ret

.text
.global syscall_entry, resume
syscall_entry:
    mov %rsp, saved_rsp(%rip)
    mov $stack_end, %rsp
    pushq $0x1b
    pushq saved_rsp(%rip)
    pushq %r11
    pushq $0x23
    pushq %rcx
    pushq $0
    pushq $256
    jmp common

.macro isr nr
isr\nr:
    .if (\nr!=8 && \nr!=10 && \nr!=11 && \nr!=12 && \nr!=13 && \nr!=14 && \nr!=17 && \nr!=21 && \nr!=29 && \nr!=30)
    pushq $0
    .endif
    pushq $\nr
    jmp common
    .pushsection .rodata
    .quad isr\nr
    .popsection
.endm
.section .rodata
.global vectors
vectors:
.text
.altmacro
.set i,0
.rept 256
    isr %i
    .set i,i+1
.endr

common:
    cld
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
    mov %rsp, %rdi
    and $-16, %rsp
    call trap
    mov %rax, %rdi
resume:
    mov %rdi, %rsp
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
    add $16, %rsp
    iretq
