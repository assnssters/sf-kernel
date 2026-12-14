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
