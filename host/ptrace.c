#include "sf.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct user_regs_struct Registers;
typedef struct Tracee {
    struct Tracee *next;
    int tid;
    bool waiting,emulated;
    long value;
    Registers saved;
    char exe[PATH_MAX],pending[PATH_MAX];
} Tracee;
static Tracee *tasks;
static Tracee *find(int tid) {
    for (Tracee *t=tasks;t;t=t->next) if (t->tid==tid) return t;
    Tracee *t=calloc(1,sizeof(*t)); if (!t) die("tracee");
    t->tid=tid; t->next=tasks; tasks=t; return t;
}
static void drop(Tracee *t) {
    Tracee **link=&tasks;
    while (*link!=t) link=&(*link)->next;
    *link=t->next; free(t);
}
static void stop(Tracee *t,bool entry) {
    Registers reg;
    if (ptrace(PTRACE_GETREGS,t->tid,0,&reg)) die("getregs");
    if (entry) {
        Request req={.nr=reg.orig_rax,.pid=t->tid,.exe=t->exe,.sp=reg.rsp-128,
                     .args={reg.rdi,reg.rsi,reg.rdx,reg.r10,reg.r8,reg.r9}};
        t->saved=reg;
        t->emulated=translate(&req,&t->value);
        strcpy(t->pending,req.next);
        reg.orig_rax=t->emulated?-1:req.nr;
        reg.rdi=req.args[0]; reg.rsi=req.args[1]; reg.rdx=req.args[2];
        reg.r10=req.args[3]; reg.r8=req.args[4]; reg.r9=req.args[5];
    } else {
        reg.rdi=t->saved.rdi; reg.rsi=t->saved.rsi; reg.rdx=t->saved.rdx;
        reg.r10=t->saved.r10; reg.r8=t->saved.r8; reg.r9=t->saved.r9;
        if (t->emulated) reg.rax=t->value;
    }
    t->waiting=entry;
    if (ptrace(PTRACE_SETREGS,t->tid,0,&reg)) die("setregs");
}
int supervise(pid_t leader) {
    int status,result=1;
    if (waitpid(leader,&status,0)!=leader || !WIFSTOPPED(status)) return 1;
    long options=PTRACE_O_TRACESYSGOOD|PTRACE_O_TRACESECCOMP|PTRACE_O_TRACEEXEC|PTRACE_O_TRACEFORK|
                 PTRACE_O_TRACECLONE|PTRACE_O_TRACEVFORK|PTRACE_O_EXITKILL;
    if (ptrace(PTRACE_SETOPTIONS,leader,0,options)) die("ptrace options");
    strcpy(find(leader)->exe,config.exe);
    if (ptrace(PTRACE_CONT,leader,0,0)) die("continue");
    while (tasks) {
        int tid=waitpid(-1,&status,__WALL);
        if (tid<0 && errno==EINTR) continue;
        if (tid<0) die("waitpid");
        Tracee *t=find(tid);
        if (WIFEXITED(status) || WIFSIGNALED(status)) {
            if (tid==leader) result=WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
            drop(t); continue;
        }
        int signo=WSTOPSIG(status),event=status>>16,deliver=0;
        if (event==PTRACE_EVENT_SECCOMP) stop(t,true);
        else if (event==PTRACE_EVENT_EXEC) {
            if (*t->pending) strcpy(t->exe,t->pending);
            t->waiting=false;
        } else if (event==PTRACE_EVENT_FORK || event==PTRACE_EVENT_CLONE || event==PTRACE_EVENT_VFORK) {
            unsigned long child;
            if (ptrace(PTRACE_GETEVENTMSG,tid,0,&child)) die("fork event");
            strcpy(find(child)->exe,t->exe);
        } else if (signo==(SIGTRAP|0x80) && t->waiting) stop(t,false);
        else if (signo!=SIGSTOP) deliver=signo;
        if (ptrace(t->waiting?PTRACE_SYSCALL:PTRACE_CONT,tid,0,deliver) && errno!=ESRCH) die("resume");
    }
    return result;
}
