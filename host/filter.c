#include "sf.h"
#include <errno.h>
#include <signal.h>
#include <sys/prctl.h>
#include <linux/filter.h>
#include <linux/seccomp.h>

extern char __executable_start[],etext[];
void start_filter(bool first) {
    if (config.trap) install_trap();
    if (!first) return; /* Linux inherits the filter over both fork and exec. */
    unsigned action=config.trap?SECCOMP_RET_TRAP:SECCOMP_RET_TRACE;
    struct sock_filter buf[256]; unsigned n=0;
#define INS(x) buf[n++]=(struct sock_filter)x
    /* The runner is statically linked at a fixed address below 4 GiB. Its
     * startup code and host_call continue to work after a guest execve. */
    INS(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,instruction_pointer)+4));
    INS(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,0,0,4));
    INS(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,instruction_pointer)));
    INS(BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,(uintptr_t)__executable_start,0,2));
    INS(BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,(uintptr_t)etext,1,0));
    INS(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW));
    INS(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,nr)));
    for (unsigned i=0;i<intercepted_count;i++) {
        INS(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,intercepted[i],0,1));
        INS(BPF_STMT(BPF_RET|BPF_K,action));
    }
    if (config.trap) {
        INS(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_rt_sigaction,1,0));
        INS(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_rt_sigprocmask,0,1));
        INS(BPF_STMT(BPF_RET|BPF_K,action));
    }
    INS(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW));
    struct sock_fprog prog={(unsigned short)n,buf};
    if (prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) || prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&prog)) die("seccomp");
}
