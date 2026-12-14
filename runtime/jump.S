/* AMD64 _JUMP_BUFFER. Restore nonvolatile registers in this thread. */
.text
.global __intrinsic_setjmp, longjmp
__intrinsic_setjmp:
    movq $0,(%rcx)
    mov %rbx,8(%rcx)
    lea 8(%rsp),%rax
    mov %rax,16(%rcx)
    mov %rbp,24(%rcx)
    mov %rsi,32(%rcx)
    mov %rdi,40(%rcx)
    mov %r12,48(%rcx)
    mov %r13,56(%rcx)
    mov %r14,64(%rcx)
    mov %r15,72(%rcx)
    mov (%rsp),%rax
    mov %rax,80(%rcx)
    stmxcsr 88(%rcx)
    fnstcw 92(%rcx)
    .irp n,6,7,8,9,10,11,12,13,14,15
    movdqu %xmm\n,16*\n(%rcx)
    .endr
    xor %eax,%eax
    ret
longjmp:
    mov %edx,%eax
    test %eax,%eax
    jnz 1f
    inc %eax
1:  mov 8(%rcx),%rbx
    mov 16(%rcx),%rsp
    mov 24(%rcx),%rbp
    mov 32(%rcx),%rsi
    mov 40(%rcx),%rdi
    mov 48(%rcx),%r12
    mov 56(%rcx),%r13
    mov 64(%rcx),%r14
    mov 72(%rcx),%r15
    ldmxcsr 88(%rcx)
    fldcw 92(%rcx)
    .irp n,6,7,8,9,10,11,12,13,14,15
    movdqu 16*\n(%rcx),%xmm\n
    .endr
    jmp *80(%rcx)
