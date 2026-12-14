#include "nt_services.h"
.text
#define FUNCTION(name) .global name ; .def name ; .scl 2 ; .type 32 ; .endef
#define SERVICE(name, id) FUNCTION(name) ; name: ; mov %rcx,%r10 ; mov $id,%eax ; syscall ; ret ;
/* Dispatch local software-device IRPs before entering the kernel VFS. */
#define NtCreateFile SfCreateFile
#define NtDeviceIoControlFile SfDeviceIoControlFile
#define NtClose SfClose
NT_SERVICES(SERVICE)

FUNCTION(RtlInitUnicodeString)
RtlInitUnicodeString:
    xor %eax,%eax
    mov %rdx,8(%rcx)
    test %rdx,%rdx
    jz 2f
1:  cmpw $0,(%rdx,%rax)
    je 2f
    add $2,%eax
    jmp 1b
2:  mov %ax,(%rcx)
    add $2,%ax
    mov %ax,2(%rcx)
    ret

/* Capture the caller at the instruction after CALL. CONTEXT is 16-byte aligned. */
FUNCTION(RtlCaptureContext)
RtlCaptureContext:
    mov %rax,120(%rcx)
    mov %rcx,128(%rcx)
    mov %rdx,136(%rcx)
    mov %rbx,144(%rcx)
    lea 8(%rsp),%rax
    mov %rax,152(%rcx)
    mov %rbp,160(%rcx)
    mov %rsi,168(%rcx)
    mov %rdi,176(%rcx)
    .irp n,8,9,10,11,12,13,14,15
    mov %r\n,120+8*\n(%rcx)
    .endr
    mov (%rsp),%rax
    mov %rax,248(%rcx)
    pushfq
    pop %rax
    mov %eax,68(%rcx)
    mov %cs,56(%rcx)
    mov %ds,58(%rcx)
    mov %es,60(%rcx)
    mov %fs,62(%rcx)
    mov %gs,64(%rcx)
    mov %ss,66(%rcx)
    movl $0x10000f,48(%rcx)
    stmxcsr 52(%rcx)
    fxsave64 256(%rcx)
    ret

FUNCTION(RtlRestoreContext)
RtlRestoreContext:
    fxrstor64 256(%rcx)
    ldmxcsr 52(%rcx)
    mov 120(%rcx),%rax
    mov 136(%rcx),%rdx
    mov 144(%rcx),%rbx
    mov 160(%rcx),%rbp
    mov 168(%rcx),%rsi
    mov 176(%rcx),%rdi
    .irp n,8,9,10,11,12,13,14,15
    mov 120+8*\n(%rcx),%r\n
    .endr
    mov 152(%rcx),%rsp
    pushq 248(%rcx)
    pushq 68(%rcx)
    popfq
    mov 128(%rcx),%rcx
    ret
