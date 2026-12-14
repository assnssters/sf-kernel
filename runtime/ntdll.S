#include "nt_services.h"
.text
#define SERVICE(name, id) .global name ; name: ; mov %rcx,%r10 ; mov $id,%eax ; syscall ; ret ;
NT_SERVICES(SERVICE)

.global RtlInitUnicodeString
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
