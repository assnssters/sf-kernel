#include "kernel.h"

#define MAX_TASK 24
static Task tasks[MAX_TASK];
static int next_id = 1;
static bool rotate;
Task *current;
u64 preemptions;

int process_list(char *out, size_t size) {
    size_t n=0;
    for (int i=0; i<MAX_TASK; ++i) {
        Task *t=&tasks[i];
        if (t->state==UNUSED || n+PATH_MAX+16 >= size) continue;
        unsigned id=t->tid;
        char digits[12]; int k=0;
        do { digits[k++]='0'+id%10; id/=10; } while (id);
        while (k) out[n++]=digits[--k];
        out[n++]=' ';
        size_t len=strlen(t->name);
        memcpy(out+n,t->name,len); n+=len;
        out[n++]='\n';
    }
    return n;
}
void signal_group(int pgid,unsigned sig) {
    for (int i=0;i<MAX_TASK;i++)
        if (tasks[i].state!=UNUSED && tasks[i].pgid==pgid) send_signal(tasks[i].tid,sig);
}
/* Retry the SYSCALL instruction on the next tick, unless interrupted. */
i64 io_wait(unsigned flags) {
    if (flags & 2048) return -E_AGAIN;
    current->state=IO_WAIT;
    current->wake_at=ticks+1;
    return current->frame.rax;
}

Task *task_find(int tid) {
    for (int i = 0; i < MAX_TASK; ++i)
        if (tasks[i].state != UNUSED && tasks[i].tid == tid) return &tasks[i];
    return NULL;
}
static Task *new_task(void) {
    for (int i = 0; i < MAX_TASK; ++i) {
        Task *t = &tasks[i];
        if (t->state != UNUSED) continue;
        memset(t, 0, sizeof(*t));
        t->tid = t->pid = next_id++;
        t->state = READY;
        return t;
    }
    return NULL;
}
static void wake(Task *t, i64 result) {
    object_put(t->waiting_on);
    t->waiting_on = NULL;
    t->frame.rax = result;
    t->wake_at = 0;
    t->state = READY;
}
static void block(enum State state, u64 key, u64 deadline) {
    current->state = state;
    current->wait_key = key;
    current->wake_at = deadline;
}
void yield(void) { rotate = true; }
int mutex_acquire(Object *o, u64 deadline) {
    Mutex *m = &o->mutex;
    lock(&m->guard);
    int rc = 0;
    if (!m->owner || m->owner == current->tid) {
        m->owner = current->tid;
        m->depth++;
    } else if (deadline && deadline <= ticks) rc = 0x102;
    else {
        ++o->refs;
        current->waiting_on = o;
        block(MUTEX_WAIT, 0, deadline);
    }
    unlock(&m->guard);
    return rc;
}
static void handoff(Object *o, bool abandoned) {
    Mutex *m = &o->mutex;
    m->owner = 0;
    m->depth = 0;
    for (int i = 0; i < MAX_TASK; ++i) {
        Task *t = &tasks[i];
        if (t->state == MUTEX_WAIT && t->waiting_on == o) {
            m->owner = t->tid;
            m->depth = 1;
            wake(t, abandoned ? 0x80 : 0);
            break;
        }
    }
}
bool mutex_release(Object *o) {
    Mutex *m = &o->mutex;
    lock(&m->guard);
    bool owner = m->owner == current->tid;
    if (owner && !--m->depth) handoff(o,false);
    unlock(&m->guard);
    return owner;
}
_Noreturn void run_init(void) {
    current = new_task();
    current->pgid=current->sid=1;
    current->umask=022;
    current->nofile[0]=current->nofile[1]=MAX_FD;
    strcopy(current->cwd,PATH_MAX,"/");
    current->files = files_create(NULL);
    CHECK(current->files);
    for (int i = 0; i < 3; ++i) CHECK(open_file("/dev/console", 2, false) == i);
    Args args = {.argc = 1, .argv = {"/init"}, .envc = 1, .env = {"PATH=/bin"}};
    char path[PATH_MAX]="/init";
    if (external_root) {
        Node *cfg=lookup("/.sfroot",false);
        const char *p=(const char *)cfg->data,*end=p+cfg->size;
        strace_enabled=equal(p,"sf.strace=1");
        p+=strlen(p)+1;
        args=(Args){.envc=5,.env={"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin","HOME=/root","TERM=dumb","LC_ALL=C","USER=root"}};
        while (p<end && args.argc<MAX_ARGS) {
            CHECK(strcopy(args.argv[args.argc++],ARG_SIZE,p)); p+=strlen(p)+1;
        }
        const char *defaults[]={"/bin/sh","/usr/bin/sh","/bin/bash","/usr/bin/bash","/bin/busybox","/usr/bin/busybox","/sbin/init","/usr/sbin/init","/init"};
        bool automatic=!args.argc;
        for (unsigned i=0;i<COUNT(defaults);i++) {
            const char *candidate=automatic?defaults[i]:args.argv[0];
            Node *file=resolve_path("/",candidate,path,true)?NULL:lookup(path,false);
            if (file && (!automatic || (file->kind==REGULAR && (file->mode&0111)))) {
                if (automatic) {
                    strcopy(args.argv[args.argc++],ARG_SIZE,candidate);
                    if (equal(candidate,"/bin/busybox") || equal(candidate,"/usr/bin/busybox"))
                        strcopy(args.argv[args.argc++],ARG_SIZE,"sh");
                }
                break;
            }
            if (!automatic) break;
        }
    }
    int rc = exec_image(path, &args);
    if (rc) {
        logstr("[init] cannot execute "); logstr(path); logstr(" errno="); number(-rc); putc('\n');
        volume_sync(true);
        halt(1);
    }
    arch_activate(current->vm, current->fs, current->gs);
    resume(&current->frame);
}

#define CLONE_VM 0x100
#define CLONE_FILES 0x400
#define CLONE_THREAD 0x10000
#define CLONE_SETTLS 0x80000
#define CLONE_PARENT_SETTID 0x100000
#define CLONE_CHILD_CLEARTID 0x200000
#define CLONE_CHILD_SETTID 0x1000000
int task_clone(u64 flags, u64 stack, u64 ptid, u64 ctid, u64 tls) {
    if (stack >= USER_TOP) return -E_INVAL;
    if ((flags & CLONE_THREAD) && !(flags & CLONE_VM)) return -E_INVAL;
    if ((flags & CLONE_SETTLS) && tls >= USER_TOP) return -E_INVAL;
    if ((flags & CLONE_PARENT_SETTID) && !vm_check(current->vm, ptid, 4, RW)) return -E_FAULT;
    if ((flags & CLONE_CHILD_SETTID) && !vm_check(current->vm, ctid, 4, RW)) return -E_FAULT;
    Task *t = new_task();
    if (!t) return -E_AGAIN;
    t->ppid = current->pid;
    t->pgid=current->pgid; t->sid=current->sid;
    t->umask=current->umask;
    memcpy(t->nofile,current->nofile,sizeof(t->nofile));
    memcpy(t->comm,current->comm,sizeof(t->comm));
    t->cmdlen=current->cmdlen; memcpy(t->cmdline,current->cmdline,t->cmdlen);
    strcopy(t->cwd,PATH_MAX,current->cwd);
    if (flags & CLONE_THREAD) { t->pid = current->pid; t->ppid = current->ppid; }
    if (flags & CLONE_VM) { t->vm = current->vm; t->vm->refs++; }
    else t->vm = vm_copy(current->vm);
    if (flags & CLONE_FILES) { t->files = current->files; t->files->refs++; }
    else t->files = files_create(current->files);
    if (!t->vm || !t->files) {
        vm_release(t->vm); files_release(t->files);
        t->state = UNUSED;
        return -E_NOMEM;
    }
    t->abi = current->abi;
    t->frame = current->frame;
    if (stack) t->frame.rsp = stack;
    t->frame.rax = 0;
    t->fs = flags & CLONE_SETTLS ? tls : current->fs;
    t->gs = current->gs;
    t->sigmask = current->sigmask;
    if (flags & CLONE_CHILD_CLEARTID) t->clear_tid = ctid;
    if (flags & CLONE_PARENT_SETTID) copyout(ptid, &t->tid, sizeof(int));
    if (flags & CLONE_CHILD_SETTID) vm_put(t->vm, ctid, &t->tid, sizeof(int));
    memcpy(t->actions, current->actions, sizeof(t->actions));
    memcpy(t->fp, current->fp, sizeof(t->fp));
    strcopy(t->name, sizeof(t->name), current->name);
    return t->tid;
}
int nt_thread(u64 start, u64 arg, u64 wrapper) {
    Vm *vm = current->vm;
    if (!vm_check(vm, start, 1, REQUIRE_EXEC) || !vm_check(vm, wrapper, 1, REQUIRE_EXEC)) return -E_INVAL;
    u64 top = vm->thread_top;
    u64 base = top - STACK_SIZE;
    if (!vm_map(vm, base, STACK_SIZE + PAGE, RW | NX)) return -E_NOMEM;
    int tid = task_clone(CLONE_VM | CLONE_THREAD | CLONE_FILES, top-40, 0, 0, 0);
    if (tid < 0) { vm_unmap(vm, base, STACK_SIZE + PAGE); return tid; }
    vm->thread_top -= STACK_SIZE + 2*PAGE;
    Task *t = task_find(tid);
    t->thread_stack = base;
    t->gs = top;
    CHECK(setup_teb(vm, top, top, tid));
    t->frame.rip = wrapper;
    t->frame.rcx = start;
    t->frame.rdx = arg;
    return tid;
}
static int wake_in(Vm *vm,u64 addr, int n) {
    int woke = 0;
    for (int i = 0; i < MAX_TASK && woke < n; ++i) {
        Task *t = &tasks[i];
        if (t->vm == vm && t->state == FUTEX && t->wait_key == addr) {
            wake(t, 0);
            woke++;
        }
    }
    return woke;
}
int futex_wake(u64 addr,int n) { return wake_in(current->vm,addr,n); }
/* Linux robust_list_head: linked list, signed offset to the futex, pending operation. */
static void owner_died(Task *t,u64 entry,i64 offset) {
    if (!entry || (entry&1)) return; /* priority inheritance is not implemented */
    u64 addr=entry+offset;
    u32 word;
    if ((addr&3) || !vm_check(t->vm,addr,4,RW) || !vm_get(t->vm,&word,addr,4)) return;
    if ((word&0x3fffffffu)!=(u32)t->tid) return;
    word=(word&0x80000000u)|0x40000000u;
    vm_put(t->vm,addr,&word,4);
    if (word&0x80000000u) wake_in(t->vm,addr,1);
}
void robust_exit(Task *t) {
    struct { u64 next; i64 offset; u64 pending; } head;
    if (!t->robust || !vm_get(t->vm,&head,t->robust,sizeof(head))) return;
    for (int i=0;i<2048 && head.next && (head.next&~1ull)!=t->robust;i++) {
        u64 addr=head.next;
        if (!vm_get(t->vm,&head.next,addr&~1ull,8)) break;
        if (addr!=head.pending) owner_died(t,addr,head.offset);
    }
    owner_died(t,head.pending,head.offset);
}
static bool child_of(Task *p, Task *t, int id) {
    return t->state != UNUSED && t->pid == t->tid && t->ppid == p->pid && (id == -1 || id == t->tid);
}
static int reap(Task *parent, Task *child, u64 out) {
    if (out && (!vm_check(parent->vm, out, 4, RW) || !vm_put(parent->vm, out, &child->status, 4))) return -E_FAULT;
    child->state = UNUSED;
    return child->tid;
}
int wait_child(int pid, u64 out, unsigned options) {
    bool found = false;
    for (int i = 0; i < MAX_TASK; ++i) {
        Task *t = &tasks[i];
        if (!child_of(current, t, pid)) continue;
        if (t->state == ZOMBIE) return reap(current, t, out);
        found = true;
    }
    if (!found) return -E_CHILD;
    if (!(options & 1)) {
        current->wait_out = out;
        block(WAIT_CHILD, pid, 0);
    }
    return 0;
}
int wait_thread(int id, u64 deadline) {
    Task *t = task_find(id);
    if (!t || t->state == ZOMBIE) return 0;
    if (deadline && deadline <= ticks) return 0x102;
    block(WAIT_THREAD, id, deadline);
    return 0;
}
static void finish(Task *t, int status) {
    t->status = status;
    t->state = ZOMBIE;
    robust_exit(t);
    if (t->clear_tid && vm_check(t->vm, t->clear_tid, 4, RW)) {
        u32 zero = 0;
        vm_put(t->vm, t->clear_tid, &zero, 4);
        wake_in(t->vm,t->clear_tid,1);
    }
    if (t->thread_stack) vm_unmap(t->vm, t->thread_stack, STACK_SIZE + PAGE);
    object_put(t->waiting_on);
    t->waiting_on = NULL;
    for (int i = 0; i < MAX_FD; ++i) {
        Object *o = t->files->slot[i];
        if (o && o->type == MUTEX_OBJ && o->mutex.owner == t->tid) handoff(o,true);
    }
    files_release(t->files); t->files = NULL;
    vm_release(t->vm); t->vm = NULL;
    for (int i = 0; i < MAX_TASK; ++i) {
        Task *p = &tasks[i];
        if (p->state == WAIT_THREAD && (int)p->wait_key == t->tid) wake(p, 0);
        if (p->state == WAIT_CHILD && child_of(p, t, (int)p->wait_key)) wake(p, reap(p, t, p->wait_out));
        if (p->ppid == t->tid) p->ppid = 1;
    }
    if (t->tid != t->pid) t->state = UNUSED;
    if (t->tid == 1) {
        strace_summary();
        if (volume_sync(true)) { logstr("[volume] flush failed\n"); status=1; }
        logstr("[init] status="); number(status); logstr(" ticks="); number(ticks);
        logstr(" timer switches="); number(preemptions); putc('\n');
        halt(status);
    }
}
void task_exit(int code, bool group) {
    if (group) for (int i = 0; i < MAX_TASK; ++i) {
        Task *t = &tasks[i];
        if (t != current && t->pid == current->pid && t->state != UNUSED && t->state != ZOMBIE)
            finish(t, (code & 255) << 8);
    }
    finish(current, (code & 255) << 8);
}

int send_signal(int tid, unsigned sig) {
    if (!tid) tid = current->pid;
    Task *t = task_find(tid);
    if (!t || t->state == ZOMBIE) return -E_SRCH;
    if (sig > 64) return -E_INVAL;
    if (!sig) return 0;
    if (t->actions[sig-1].handler == 1 || (sig==17 && !t->actions[sig-1].handler)) return 0;
    u64 bit = 1ull << (sig-1);
    t->sender[sig-1] = current->pid;
    t->pending |= bit;
    if (!(t->sigmask & bit) && t->state != READY) {
        t->io_deadline=0;
        wake(t, -E_INTR);
    }
    return 0;
}
void alarm_tick(void) {
    for (unsigned i=0;i<COUNT(tasks);i++) {
        Task *t=tasks+i;
        if (t->state==UNUSED || t->state==ZOMBIE || !t->alarm_at || ticks<t->alarm_at) continue;
        t->alarm_at=t->alarm_period?t->alarm_at+t->alarm_period:0;
        send_signal(t->tid,14);
        t->sender[13]=0;
    }
}
void task_fault(unsigned sig) {
    if (current->abi == WINDOWS || current->actions[sig-1].handler <= 1 ||
        (current->sigmask & (1ull << (sig-1)))) finish(current, sig);
    else send_signal(current->tid, sig);
}
/* x86-64 Linux rt_sigframe. The kernel's sigset_t here is one 64-bit word. */
struct SigContext {
    u64 r8,r9,r10,r11,r12,r13,r14,r15,rdi,rsi,rbp,rbx,rdx,rax,rcx,rsp,rip,flags;
    u16 cs,gs,fs,ss;
    u64 error,vector,oldmask,cr2,fpstate,reserved[8];
};
struct SigFrame {
    u64 restorer;
    struct {
        u64 flags, link, stack, stack_flags, stack_size;
        struct SigContext regs;
        u64 mask;
    } uc;
    struct { int signo, error, code, pad; u64 value; u8 other[104]; } info;
    u8 fp[512];
};
_Static_assert(offsetof(struct SigFrame,uc.regs) == 48 && offsetof(struct SigFrame,info) == 312,
               "Linux rt_sigframe layout");
static void deliver(void) {
    u64 pending = current->pending & ~current->sigmask;
    if (!pending) return;
    unsigned idx = __builtin_ctzll(pending);
    u64 bit = 1ull << idx;
    current->pending &= ~bit;
    Action a = current->actions[idx];
    if (a.handler == 1 || (!a.handler && idx == 16)) return;
    if (!a.handler || idx == 8) { finish(current, idx+1); return; }
    Frame *f = &current->frame;
    struct SigFrame sf = {0};
    /* Keep the red zone intact and align the FXSAVE area to 64 bytes. */
    u64 fp = (f->rsp - 128 - sizeof(sf.fp)) & ~63ull;
    u64 sp = fp - offsetof(struct SigFrame,fp);
    sf.restorer = a.restorer;
    sf.uc.flags = 6;
    sf.uc.stack_flags = 2;
    sf.uc.mask = current->sigmask;
    sf.uc.regs = (struct SigContext){
        f->r8,f->r9,f->r10,f->r11,f->r12,f->r13,f->r14,f->r15,f->rdi,f->rsi,
        f->rbp,f->rbx,f->rdx,f->rax,f->rcx,f->rsp,f->rip,f->flags,
        0x23,0,0,0x1b,f->error,f->vector,current->sigmask,0,fp,{0}
    };
    memcpy(sf.fp,current->fp,sizeof(sf.fp));
    sf.info.signo = idx+1;
    sf.info.value = current->sender[idx];
    if (f->vector < 32) {
        sf.info.code = 1;
        sf.info.value = f->rip;
        if (f->vector == 14) {
            __asm__ volatile("mov %%cr2,%0" : "=r"(sf.uc.regs.cr2));
            sf.info.value = sf.uc.regs.cr2;
            if (f->error & 1) sf.info.code = 2;
        }
    }
    if (!vm_check(current->vm, a.handler, 1, REQUIRE_EXEC) || !copyout(sp, &sf, sizeof(sf))) {
        finish(current, 11); return;
    }
    current->sigmask |= a.mask;
    if (!(a.flags & 0x40000000)) current->sigmask |= bit;
    current->sigmask &= ~((1ull<<8) | (1ull<<18));
    if (a.flags & 0x80000000) current->actions[idx].handler = 0;
    f->rsp = sp; f->rip = a.handler; f->rdi = idx+1;
    f->rsi = sp + offsetof(struct SigFrame,info);
    f->rdx = sp + offsetof(struct SigFrame,uc);
    f->flags &= ~0x400ull;
}
int signal_return(void) {
    struct SigFrame sf;
    struct SigContext *r = &sf.uc.regs;
    if (!copyin(&sf,current->frame.rsp-8,offsetof(struct SigFrame,fp)) ||
        r->rip >= USER_TOP || r->rsp >= USER_TOP) return -E_FAULT;
    if (r->fpstate) {
        if (!copyin(sf.fp,r->fpstate,sizeof(sf.fp))) return -E_FAULT;
        /* Only accept the portable MXCSR bits before restoring in ring 0. */
        *(u32 *)(sf.fp+24) &= 0xffbf;
        memcpy(current->fp,sf.fp,sizeof(sf.fp));
    }
    current->sigmask = sf.uc.mask & ~((1ull<<8) | (1ull<<18));
    current->frame = (Frame){
        r->r15,r->r14,r->r13,r->r12,r->r11,r->r10,r->r9,r->r8,r->rdi,r->rsi,
        r->rbp,r->rdx,r->rcx,r->rbx,r->rax,256,0,r->rip,0x23,(r->flags & 0xcd5) | 0x202,r->rsp,0x1b
    };
    return 0;
}
Frame *schedule(bool timer) {
    Task *previous = current;
    int start = current - tasks;
    if (rotate || timer || current->state != READY) ++start;
    rotate = false;
    for (;;) {
        for (int i = 0; i < MAX_TASK; ++i) {
            Task *t = &tasks[(start + i) % MAX_TASK];
            if (t->state==IO_WAIT && t->wake_at<=ticks) {
                t->frame.rip-=2;
                wake(t,t->frame.rax);
            } else if (t->state > ZOMBIE && t->wake_at && t->wake_at <= ticks)
                wake(t, t->state == FUTEX ? -E_TIMEDOUT : t->state == SLEEPING ? 0 : 0x102);
            if (t->state != READY) continue;
            current = t;
            deliver();
            if (t->state != READY) continue;
            if (t->frame.rip >= USER_TOP || t->frame.rsp >= USER_TOP) { finish(t,11); continue; }
            if (timer && current != previous) ++preemptions;
            arch_activate(t->vm, t->fs, t->gs);
            return &t->frame;
        }
        __asm__ volatile("sti; hlt; cli" ::: "memory");
    }
}
