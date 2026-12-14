.section .start,"ax"
.global start
start:
    msr daifset,#15
    msr spsel,#1
    ldr x0,=stack_end
    mov sp,x0
    ldr x1,=__bss
1:  stp xzr,xzr,[x1],#16
    cmp x1,x0
    b.lo 1b
    adr x0,vectors
    msr vbar_el1,x0
    mov x0,#0x300000
    msr cpacr_el1,x0
    isb
    bl kernel_main
    b .
    .ltorg

.altmacro
.macro save_pair a,b
    stp x\a,x\b,[sp,#(8*\a)]
.endm
.macro load_pair a,b
    ldp x\a,x\b,[x30,#(8*\a)]
.endm
.macro simd op,a,b
    \op q\a,q\b,[x0,#(16*\a)]
.endm
.macro vector target
    .balign 128
    b \target
.endm
.balign 2048
vectors:
    .rept 8
    vector kernel_fault
    .endr
    vector sync_user
    vector irq_user
    .rept 6
    vector kernel_fault
    .endr
.balign 128
sync_user:
    sub sp,sp,#288
    stp x0,x1,[sp]
    mov x1,#0
    b save
irq_user:
    sub sp,sp,#288
    stp x0,x1,[sp]
    mov x1,#1
save:
    .irp n,2,4,6,8,10,12,14,16,18,20,22,24,26,28
    save_pair \n,%(\n+1)
    .endr
    mrs x2,sp_el0
    stp x30,x2,[sp,#240]
    mrs x2,elr_el1
    mrs x3,spsr_el1
    stp x2,x3,[sp,#256]
    mrs x2,fpcr
    mrs x3,fpsr
    stp x2,x3,[sp,#272]
    mov x0,sp
    bl arm_trap
    add sp,sp,#288
.global resume
resume:
    mov x30,x0
    ldp x2,x3,[x30,#272]
    msr fpcr,x2
    msr fpsr,x3
    ldp x2,x3,[x30,#256]
    msr elr_el1,x2
    msr spsr_el1,x3
    ldr x2,[x30,#248]
    msr sp_el0,x2
    .irp n,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28
    load_pair \n,%(\n+1)
    .endr
    ldr x30,[x30,#240]
    eret

.global arm_save_fp,arm_load_fp
arm_save_fp:
    .irp n,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30
    simd stp,\n,%(\n+1)
    .endr
    ret
arm_load_fp:
    .irp n,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30
    simd ldp,\n,%(\n+1)
    .endr
    ret
