#define _GNU_SOURCE
#include "run.h"
#include "amd64.h"
#include <errno.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
void install_filter(void) {
    /* sfrun is static, linked at 0x50000000. Its loader and host_call execute
       in this range on every exec. Only guest path/identity calls need translation. */
    unsigned action=config.trap?SECCOMP_RET_TRAP:SECCOMP_RET_TRACE;
    struct sock_filter code[256]; unsigned n=0;
#define EMIT(ins) code[n++]=(struct sock_filter)ins
#define CHECK_NR(nr) do { EMIT(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,nr,0,1)); EMIT(BPF_STMT(BPF_RET|BPF_K,action)); } while (0)
    EMIT(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,instruction_pointer)+4));
    EMIT(BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,0,0,4));
    EMIT(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,instruction_pointer)));
    EMIT(BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,0x50000000,0,2));
    EMIT(BPF_JUMP(BPF_JMP|BPF_JGE|BPF_K,0x51000000,1,0));
    EMIT(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW));
    EMIT(BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,nr)));
    for (unsigned i=0;i<COUNT(paths);i++) CHECK_NR(paths[i].nr);
    for (unsigned i=0;i<(config.trap?COUNT(extra):1);i++) CHECK_NR(extra[i]);
    if (config.fake_root) for (unsigned i=0;i<COUNT(fake_ids);i++) CHECK_NR(fake_ids[i]);
    EMIT(BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW));
    struct sock_fprog filter={n,code};
    if (prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) || prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&filter)) {
        perror("sfrun: seccomp"); _exit(125);
    }
}
static int handle_trace(pid_t pid) {
    struct user_regs_struct regs;
    if (ptrace(PTRACE_GETREGS,pid,0,&regs)) return -1;
    struct Request r={regs.orig_rax,{regs.rdi,regs.rsi,regs.rdx,regs.r10,regs.r8,regs.r9},pid,regs.rsp-256};
    long result;
    if (translate(&r,&result)) { regs.orig_rax=-1; regs.rax=result; }
    else {
        regs.orig_rax=r.nr;
        regs.rdi=r.a[0]; regs.rsi=r.a[1]; regs.rdx=r.a[2];
        regs.r10=r.a[3]; regs.r8=r.a[4]; regs.r9=r.a[5];
    }
    return ptrace(PTRACE_SETREGS,pid,0,&regs);
}
int supervise(pid_t first) {
    int status,ret=125;
    if (waitpid(first,&status,0)<0 || !WIFSTOPPED(status)) return ret;
    long opts=PTRACE_O_TRACEFORK|PTRACE_O_TRACEVFORK|PTRACE_O_TRACECLONE|PTRACE_O_TRACEEXEC|
              PTRACE_O_TRACESECCOMP|PTRACE_O_EXITKILL;
    if (ptrace(PTRACE_SETOPTIONS,first,0,opts) || ptrace(PTRACE_CONT,first,0,0)) { perror("sfrun: ptrace"); return ret; }
    for (;;) {
        pid_t pid=waitpid(-1,&status,__WALL);
        if (pid<0) { if (errno==EINTR) continue; break; }
        if (WIFEXITED(status) || WIFSIGNALED(status)) {
            if (pid==first) ret=WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
            continue;
        }
        int sig=WSTOPSIG(status),event=status>>16;
        if (event==PTRACE_EVENT_SECCOMP && handle_trace(pid)) { perror("sfrun: trace"); kill(pid,SIGKILL); }
        if (event || sig==SIGSTOP) sig=0;
        ptrace(PTRACE_CONT,pid,0,sig);
    }
    return ret;
}
static void handle_trap(int sig,siginfo_t *info,void *context) {
    (void)sig;
    greg_t *g=((ucontext_t *)context)->uc_mcontext.gregs;
    char scratch[24576];
    struct Request r={info->si_syscall,{g[REG_RDI],g[REG_RSI],g[REG_RDX],g[REG_R10],g[REG_R8],g[REG_R9]},
                      0,(uintptr_t)(scratch+sizeof(scratch))};
    long result;
    if (!translate(&r,&result)) {
        long *a=r.a;
        result=host_call(r.nr,a[0],a[1],a[2],a[3],a[4],a[5]);
        if (r.nr==SYS_rt_sigprocmask && !result) {
            ucontext_t *uc=context;
            if (a[2]) __builtin_memcpy((void *)a[2],&uc->uc_sigmask,8);
            if (a[1]) host_call(SYS_rt_sigprocmask,0,0,(long)&uc->uc_sigmask,8,0,0);
            sigdelset(&uc->uc_sigmask,SIGSYS);
        }
    }
    g[REG_RAX]=result;
}
void trap_start(void) {
    sigset_t set; sigemptyset(&set); sigaddset(&set,SIGSYS);
    struct sigaction action={.sa_sigaction=handle_trap,.sa_flags=SA_SIGINFO|SA_RESTART};
    if (sigaction(SIGSYS,&action,NULL)) { perror("sfrun: SIGSYS"); _exit(125); }
    if (sigprocmask(SIG_UNBLOCK,&set,NULL)) { perror("sfrun: sigprocmask"); _exit(125); }
}
