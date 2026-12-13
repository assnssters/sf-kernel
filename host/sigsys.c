#include "sf.h"
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <ucontext.h>

/* The Linux x86-64 kernel ABI uses just the low 64 bits of sigset_t. Changes
 * made by the guest must survive the sigreturn that finishes this syscall. */
static long mask_change(ucontext_t *uc,long *a) {
    if (a[3]!=8) return -EINVAL;
    uint64_t old,change;
    memcpy(&old,&uc->uc_sigmask,8);
    long pid=CALL(getpid,0,0,0,0,0,0);
    if (a[1]) {
        struct iovec local={&change,8},remote={(void *)a[1],8};
        if (CALL(process_vm_readv,pid,&local,1,&remote,1,0)!=8) return -EFAULT;
        switch (a[0]) {
        case SIG_BLOCK: change|=old; break;
        case SIG_UNBLOCK: change=old&~change; break;
        case SIG_SETMASK: break;
        default: return -EINVAL;
        }
        change&=~(1ull<<(SIGSYS-1));
        memcpy(&uc->uc_sigmask,&change,8);
    }
    if (a[2]) {
        struct iovec local={&old,8},remote={(void *)a[2],8};
        if (CALL(process_vm_writev,pid,&local,1,&remote,1,0)!=8) return -EFAULT;
    }
    return 0;
}
static long run(Request *r,ucontext_t *uc) {
    long *a=r->args,result;
    if (r->nr==SYS_rt_sigprocmask) return mask_change(uc,a);
    if (r->nr==SYS_rt_sigaction) {
        if (a[0]==SIGSYS) {
            if (a[3]!=8) return -EINVAL;
            if (a[2]) {
                uint64_t empty[4]={0};
                struct iovec local={empty,sizeof(empty)},remote={(void *)a[2],sizeof(empty)};
                if (CALL(process_vm_writev,r->pid,&local,1,&remote,1,0)!=(long)sizeof(empty)) return -EFAULT;
            }
            return 0;
        }
        return CALL(rt_sigaction,a[0],a[1],a[2],a[3],0,0);
    }
    size_t size=3*PATH_MAX;
    if (r->nr==SYS_execve || r->nr==SYS_execveat) size+=sizeof(config)+ARG_MAX_SF*8;
    long mem=CALL(mmap,0,size,PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_PRIVATE,-1,0);
    if (mem<0) return mem;
    r->sp=mem+size;
    if (!translate(r,&result)) {
        if (r->nr==SYS_execve) CALL(rt_sigprocmask,SIG_SETMASK,&uc->uc_sigmask,0,8,0,0);
        result=host_call(r->nr,a[0],a[1],a[2],a[3],a[4],a[5]);
    }
    CALL(munmap,mem,size,0,0,0,0);
    return result;
}
static void dispatch(int signo,siginfo_t *info,void *ctx) {
    (void)signo;
    ucontext_t *uc=ctx;
    greg_t *g=uc->uc_mcontext.gregs;
    Request r={.nr=info->si_syscall,.pid=CALL(getpid,0,0,0,0,0,0),.exe=config.exe,
               .args={g[REG_RDI],g[REG_RSI],g[REG_RDX],g[REG_R10],g[REG_R8],g[REG_R9]}};
    g[REG_RAX]=run(&r,uc);
}
void install_trap(void) {
    stack_t stack={.ss_size=256*1024};
    stack.ss_sp=mmap(NULL,stack.ss_size,PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_PRIVATE,-1,0);
    if (stack.ss_sp==MAP_FAILED || sigaltstack(&stack,NULL)) die("signal stack");
    struct sigaction action={.sa_sigaction=dispatch,.sa_flags=SA_SIGINFO|SA_RESTART|SA_ONSTACK};
    sigfillset(&action.sa_mask);
    if (sigaction(SIGSYS,&action,NULL)) die("SIGSYS");
    sigset_t mask; sigemptyset(&mask); sigaddset(&mask,SIGSYS);
    if (sigprocmask(SIG_UNBLOCK,&mask,NULL)) die("SIGSYS mask");
}
