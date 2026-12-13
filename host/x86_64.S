/* Linux x86-64 syscall trampoline, independent of libc's errno and FS. */
.text
.global host_call
host_call:
    mov %rdi,%rax
    mov %rsi,%rdi
    mov %rdx,%rsi
    mov %rcx,%rdx
    mov %r8,%r10
    mov %r9,%r8
    mov 8(%rsp),%r9
    syscall
    ret

.global enter_guest
enter_guest:
    mov %rdi,%r12
    mov %rsi,%rsp
    mov $158,%eax
    mov $0x1002,%edi
    xor %esi,%esi
    syscall
    xor %ebp,%ebp
    xor %edx,%edx
    jmp *%r12
.section .note.GNU-stack,"",@progbits
