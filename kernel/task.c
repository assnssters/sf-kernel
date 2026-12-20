#include "kernel.h"
#include "sfpkg.h"

static Task *tasks;
static int next_id = 1;
static bool rotate;
Task *current;
bool host_stdio;
u64 preemptions;
unsigned load_average[3];
int last_task_id(void) { return next_id-1; }
/* PR_SET_PDEATHSIG state. Task has no field for it and kernel.h is fixed,
 * so keep a small side table keyed by tid. */
#define MAX_PDEATHSIG 64
static struct { int tid, sig; } pdeath[MAX_PDEATHSIG];
static int pdeath_index(int tid, bool create) {
    int free_slot = -1;
    for (int i = 0; i < MAX_PDEATHSIG; ++i) {
        if (pdeath[i].tid == tid) return i;
        if (free_slot < 0 && !pdeath[i].tid) free_slot = i;
    }
    if (!create || free_slot < 0) return -1;
    pdeath[free_slot].tid = tid;
    pdeath[free_slot].sig = 0;
    return free_slot;
}
int task_pdeath_sig(int tid) { int i = pdeath_index(tid, false); return i < 0 ? 0 : pdeath[i].sig; }
int task_set_pdeath_sig(int tid, int sig) {
    int i = pdeath_index(tid, true);
    if (i < 0) return -E_AGAIN;
    pdeath[i].sig = sig;
    return 0;
}
static void sample_load(void) {
    static u64 next=5*HZ;
    static u64 scaled[3];
    if (ticks<next) return;
    unsigned running=0;
    for (int i=0;i<MAX_TASK;i++) if (tasks[i].state==READY && !tasks[i].suspended) running++;
    /* exp(-5s / {1,5,15} minutes), in Q16. */
    static const unsigned decay[]={60296,64453,65173};
    for (unsigned i=0;i<3;i++) {
        scaled[i]=(scaled[i]*decay[i]+32768)/65536+running*(65536-decay[i]);
        load_average[i]=(scaled[i]*100+32768)/65536;
    }
    next=ticks+5*HZ;
}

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
    for (int i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        /* A Windows control event starts one handler thread per process. */
        if (t && t->pgid==pgid && (t->abi!=WINDOWS || process_find(t->pid)==t)) send_signal(t->tid,sig);
    }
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
Task *task_at(unsigned i) {
    if (i>=MAX_TASK) return NULL;
    Task *t=tasks+i;
    return t->state!=UNUSED && t->state!=ZOMBIE?t:NULL;
}
/* The main thread can exit while other threads still own the image. */
Task *process_find(int pid) {
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (t && t->pid==pid) return t;
    }
    return NULL;
}
void process_times(Vm *vm,u64 *times,bool exited) {
    const u64 epoch=(boot_time+11644473600ull)*10000000;
    times[0]=epoch+vm->created*(10000000/HZ);
    times[1]=exited?epoch+uptime_ticks()*(10000000/HZ):0;
    times[2]=vm->kernel_time;
    times[3]=vm->user_time;
}
void account_io(bool write,i64 bytes) {
    if (bytes<0 || current->state==IO_WAIT) return;
    IoCounters *io=&current->vm->io;
    if (write) { io->writes++; io->write_bytes+=bytes; }
    else { io->reads++; io->read_bytes+=bytes; }
}
/* A name exists only while a process holds a handle. Looking through the
 * small process tables keeps the namespace free of extra object references. */
Object *named_object(const char *name,bool fold) {
    bool global=starts(name,"Global\\");
    for (unsigned i=0;i<MAX_TASK;i++) {
        Files *files=tasks[i].files;
        if (tasks[i].state==UNUSED || !files) continue;
        for (int j=0;j<MAX_FD;j++) {
            Object *o=files->slot[j];
            if (!o || !o->nt_name || (!global && o->tty!=current->tty)) continue;
            if (fold?iequal(o->nt_name,name):equal(o->nt_name,name)) return o;
        }
    }
    return NULL;
}
static Task *new_task(void) {
    for (int i = 0; i < MAX_TASK; ++i) {
        Task *t = &tasks[i];
        if (t->state != UNUSED) continue;
        memset(t, 0, sizeof(*t));
        t->tid = t->pid = next_id++;
        t->state = READY;
        int p = pdeath_index(t->tid, false);
        if (p >= 0) { pdeath[p].tid = 0; pdeath[p].sig = 0; }
        return t;
    }
    return NULL;
}
void task_wake(Task *t, i64 result) {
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
            task_wake(t, abandoned ? 0x80 : 0);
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
    /* Leave room for service dispatchers and workers outside the low mapping. */
    tasks=kmalloc(MAX_TASK*sizeof(*tasks));
    CHECK(tasks);
    current = new_task();
    current->cred=(Credentials){.ngroups=1,.effective=ID_CAPS,.permitted=ID_CAPS};
    current->pgid=current->sid=1;
    current->umask=022;
    strcopy(current->cwd,PATH_MAX,"/");
    current->files = files_create(NULL);
    CHECK(current->files);
    for (int i = 0; i < 3; ++i) CHECK(open_file("/dev/console", 2, false) == i);
    Args *args=kmalloc(sizeof(*args));
    CHECK(args);
    char path[PATH_MAX]="/init";
    if (external_root) {
        Node *cfg=lookup("/.sfroot",false);
        /* The config file is not NUL-terminated: copy it so the option and
         * argument strings below can be read as C strings safely. */
        static char config[4096];
        unsigned size=cfg->size<sizeof(config)-1?cfg->size:sizeof(config)-1;
        memcpy(config,cfg->data,size); config[size]=0;
        sfpkg_cmdline();
        cfg=lookup("/.sfroot",false);
        size=cfg->size<sizeof(config)-1?cfg->size:sizeof(config)-1;
        memcpy(config,cfg->data,size); config[size]=0;
        const char *p=config,*end=p+size;
        strace_enabled=equal(p,"sf.strace=1");
        host_stdio=equal(p,"sf.exe") || equal(p,"sf.exe.stdin");
        quiet_exec=host_stdio || equal(p,"sf.quiet=1");
        if (host_stdio) {
            /* The open descriptions retain their stream even when a child
             * inherits stdout as stderr or duplicates a standard handle. */
            object(1,FILE_OBJ)->stream=1;
            object(2,FILE_OBJ)->stream=2;
            if (equal(p,"sf.exe.stdin")) {
                close_fd(0);
                CHECK(open_file("/.sfstdin",0,false)==0);
            }
        }
        p+=strlen(p)+1;
        const char *env[]={"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/Windows/Apps:/Windows/System32:/.sfbin","HOME=/root","TERM=linux","LC_ALL=C","USER=root"};
        for (unsigned i=0;i<COUNT(env);i++) CHECK(strcopy(args->env[args->envc++],ARG_SIZE,env[i]));
        while (p<end && args->argc<MAX_ARGS) {
            CHECK(strcopy(args->argv[args->argc++],ARG_SIZE,p)); p+=strlen(p)+1;
        }
        const char *defaults[]={"/.sfinit","/bin/bash","/bin/sh","/bin/busybox","/sbin/init","/init"};
        bool automatic=!args->argc;
        for (unsigned i=0;i<COUNT(defaults);i++) {
            const char *candidate=automatic?defaults[i]:args->argv[0];
            if (!resolve_path("/",candidate,path,true) && lookup(path,false)) {
                if (automatic) {
                    strcopy(args->argv[args->argc++],ARG_SIZE,candidate);
                    if (equal(candidate,"/bin/busybox")) strcopy(args->argv[args->argc++],ARG_SIZE,"sh");
                }
                break;
            }
            if (!automatic) break;
        }
    } else {
        strcopy(args->argv[args->argc++],ARG_SIZE,path);
        strcopy(args->env[args->envc++],ARG_SIZE,"PATH=/bin");
#ifdef __aarch64__
        Node *cfg=lookup("/.sfargs",false);
        if (cfg && cfg->size && !cfg->data[cfg->size-1]) {
            const char *p=(const char *)cfg->data,*end=p+cfg->size;
            while (p<end && args->argc<MAX_ARGS) {
                CHECK(strcopy(args->argv[args->argc++],ARG_SIZE,p)); p+=strlen(p)+1;
            }
        }
#endif
    }
    int rc = exec_image(path, args);
    kfree(args);
    if (rc) {
        logstr("[init] cannot execute "); logstr(path); logstr(" errno="); number(-rc); putc('\n');
        volume_sync(true);
        halt(1);
    }
#ifndef __aarch64__
    /* Only the external session manager starts persistent services. */
    if (external_root && equal(path,"/.sfinit")) scm_boot();
#endif
    arch_activate(current->vm, current->fs, current->gs);
    resume(&current->frame);
}

#define CLONE_VM 0x100
#define CLONE_FILES 0x400
#define CLONE_VFORK 0x4000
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
    t->cred=current->cred;
    t->pgid=current->pgid; t->sid=current->sid;
    t->tty=current->tty;
    t->detached_console=current->detached_console;
    t->umask=current->umask;
    t->denied=current->denied;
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
    memcpy(t->comm,current->comm,sizeof(t->comm));
    if (flags & CLONE_VFORK) {
        /* The parent sleeps until the child execs or exits, like vfork(). */
        t->vfork = true;
        block(WAIT_CHILD, t->tid, 0);
    }
    return t->tid;
}
#ifndef __aarch64__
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
    CHECK(setup_teb(vm, top, top, tid));
    t->frame.rip = wrapper;
    if (vm->pe32) {
        u32 stack[5]={0,start,arg};
        t->fs=top; t->frame.rsp=top-sizeof(stack);
        CHECK(vm_put(vm,t->frame.rsp,stack,sizeof(stack)));
    } else {
        t->gs=top; t->frame.rcx=start; t->frame.rdx=arg;
    }
    return tid;
}
/* Build an independent image and initialize child DLLs on the child's stack. */
int nt_spawn(const char *path,const char *cwd,const Args *args,const NtSpawn *opts) {
    Task *parent=current,*t=new_task();
    if (!t) return -E_AGAIN;
    t->ppid=parent->pid;
    t->cred=parent->cred;
    t->pgid=opts->detached?t->pid:parent->pgid;
    t->sid=opts->detached?t->pid:parent->sid;
    t->tty=parent->tty;
    t->detached_console=opts->detached || parent->detached_console;
    t->denied=parent->denied|opts->denied;
    t->nt_child=true; t->suspended=opts->suspended; t->umask=parent->umask;
    strcopy(t->cwd,PATH_MAX,cwd);
    t->files=files_create(NULL);
    if (!t->files) { t->state=UNUSED; return -E_NOMEM; }
    /* STARTUPINFO redirects the first three slots. Access belongs to the
     * selected handle, even if two streams refer to the same object. */
    for (int i=0;i<MAX_FD;i++) {
        int src=i<3?opts->stdio[i]:i;
        if (src<0 || (i>=3 && (!opts->inherit || !(parent->files->handle_flags[src]&1)))) continue;
        if (opts->detached && parent->files->console[src]) continue;
        Object *o=parent->files->slot[src];
        t->files->slot[i]=o; o->refs++;
        t->files->handle_flags[i]=parent->files->handle_flags[src];
        t->files->console[i]=parent->files->console[src];
        t->files->access[i]=parent->files->access[src];
    }
    current=t;
    int rc=exec_image(path,args);
    current=parent;
    if (!rc && t->abi==WINDOWS) {
        /* A service starts outside every interactive console scope. */
        t->vm->console=opts->console;
        if (opts->detached) t->vm->console.pgid=0;
        t->vm->explicit_stdio=opts->explicit_stdio;
    }
    if (!rc) return t->tid;
    files_release(t->files); t->state=UNUSED;
    return rc;
}
#endif
int futex_wake(u64 addr, int n) {
    int woke = 0;
    for (int i = 0; i < MAX_TASK && woke < n; ++i) {
        Task *t = &tasks[i];
        if (t->vm == current->vm && t->state == FUTEX && t->wait_key == addr) {
            task_wake(t, 0);
            woke++;
        }
    }
    return woke;
}
static bool child_of(Task *p, Task *t, int id) {
    return t->state != UNUSED && !t->nt_child && t->pid == t->tid && t->ppid == p->pid && (id == -1 || id == t->tid);
}
static int reap(Task *parent, Task *child, u64 out) {
    if (out && (!vm_check(parent->vm, out, 4, RW) || !vm_put(parent->vm, out, &child->status, 4))) return -E_FAULT;
    child->state = UNUSED;
    int i = pdeath_index(child->tid, false);
    if (i >= 0) { pdeath[i].tid = 0; pdeath[i].sig = 0; }
    return child->tid;
}
static int queue_signal(Task *t,unsigned sig,const Task *child) {
    if (!t || t->state==ZOMBIE || t->state==WAIT_SHUTDOWN) return -E_SRCH;
    if (sig>64) return -E_INVAL;
    if (!sig) return 0;
    if (t->actions[sig-1].handler==1 || ((sig==17 || sig==28) && !t->actions[sig-1].handler)) return 0;
    u64 bit=1ull<<(sig-1);
    if (!(t->pending&bit)) {
        t->sender[sig-1]=child?child->pid:current->pid;
        if (sig==17) {
            t->child_status=child?child->status:-1;
            t->child_uid=child?child->cred.uid[0]:current->cred.uid[0];
        }
        t->pending|=bit;
    }
    if (!(t->sigmask & bit) && t->state!=READY && t->state!=WAIT_SIGNAL) {
#ifndef __aarch64__
        /* A Win32 Ctrl+C handler runs on its own thread, even when the
         * receiving thread is blocked in a non-alertable wait. */
        if (t->abi==WINDOWS && sig==2 && t->vm->console_handler) return 0;
        if (t->state==WAIT_SERVICE) scm_detach(t->tid,0);
#endif
        task_wake(t,-E_INTR);
    }
    return 0;
}
int send_signal(int tid,unsigned sig) {
    return queue_signal(task_find(tid?tid:current->pid),sig,NULL);
}
static void notify_parent(Task *child) {
    if (child->nt_child || child->tid!=child->pid) return;
    /* A vfork parent is not waiting for a status: it resumes from clone. */
    for (int i=0;i<MAX_TASK;i++) {
        Task *p=tasks+i;
        if (p->state==WAIT_CHILD && (int)p->wait_key==child->tid && !p->wait_out) {
            task_wake(p,0);
            return;
        }
    }
    /* Complete waitpid before queuing SIGCHLD so a handler cannot turn a
     * successful wait into EINTR. Shells can also wait via sigsuspend. */
    for (int i=0;i<MAX_TASK;i++) {
        Task *p=tasks+i;
        if (p->state==WAIT_CHILD && child_of(p,child,(int)p->wait_key)) {
            task_wake(p,reap(p,child,p->wait_out));
            break;
        }
    }
    Task *parent=process_find(child->ppid);
    if (parent && parent->abi==LINUX) queue_signal(parent,17,child);
}
int wait_child(int pid, u64 out, unsigned options) {
    bool found = false;
    for (int i = 0; i < MAX_TASK; ++i) {
        Task *t = &tasks[i];
        if (!child_of(current, t, pid)) continue;
        if (t->state == ZOMBIE && !process_find(t->pid)) return reap(current, t, out);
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
static void finish_code(Task *t, int status,u32 code) {
    t->status = status;
#ifndef __aarch64__
    /* Park init inside the kernel until the last dispatcher releases its files. */
    if (t->tid==1 && t->state!=WAIT_SHUTDOWN && scm_shutdown()) {
        t->state=WAIT_SHUTDOWN;
        t->wake_at=0;
        return;
    }
#endif
    t->state = ZOMBIE;
    if (t->clear_tid && vm_check(t->vm, t->clear_tid, 4, RW)) {
        u32 zero = 0;
        vm_put(t->vm, t->clear_tid, &zero, 4);
        futex_wake(t->clear_tid, 1);
    }
    if (t->thread_stack) vm_unmap(t->vm, t->thread_stack, STACK_SIZE + PAGE);
    object_put(t->waiting_on);
    t->waiting_on = NULL;
    for (int i = 0; i < MAX_FD; ++i) {
        Object *o = t->files->slot[i];
        if (o && o->type == MUTEX_OBJ && o->mutex.owner == t->tid) handoff(o,true);
    }
    bool last=true;
    for (int i=0;i<MAX_TASK;i++) {
        Task *peer=&tasks[i];
        if (peer->pid==t->pid && peer->state!=UNUSED && peer->state!=ZOMBIE) last=false;
    }
    if (last) unlock_records(t->pid,NULL);
    if (last && t->pid==t->sid) tty_end_session(t->sid);
    if (last && t->abi==LINUX && linux_sync_views(t,0,USER_TOP,false)) logstr("[section] Linux writeback failed\n");
#ifndef __aarch64__
    if (last && t->abi==WINDOWS) nt_flush_views(t);
    if (last) display_detach(t->pid);
    if (t->abi==WINDOWS) scm_detach(t->tid,last?t->pid:0);
#endif
    files_release(t->files); t->files = NULL;
    /* ExitThread can leave the leader's thread handle signaled while the
     * process still owns the terminal. Report the last exit to waitpid. */
    Task *exited=last?task_find(t->pid):NULL;
    if (exited) exited->status=status;
    for (int i = 0; i < MAX_TASK; ++i) {
        Task *p = &tasks[i];
        if (p->state!=UNUSED && p->files && p->abi==WINDOWS) {
            for (int j=0;j<MAX_FD;j++) {
                Object *o=p->files->slot[j];
                if (!o) continue;
                if (o->type==THREAD_OBJ && o->id==t->tid) o->flags=code;
                if (last && o->type==PROCESS_OBJ && o->id==t->pid) {
                    o->flags=code; o->parent=t->ppid; o->session=t->tty+1;
                    process_times(t->vm,o->times,true);
                }
            }
        }
        if (p->state == WAIT_THREAD && (int)p->wait_key == t->tid) task_wake(p, 0);
        if (last && p->state!=UNUSED && p->ppid==t->pid) {
            p->ppid=1;
            /* PR_SET_PDEATHSIG: the child asked for a signal when its
             * parent dies. Deliver it now, like the Linux kernel does. */
            int sig = task_pdeath_sig(p->tid);
            if (sig) send_signal(p->tid, (unsigned)sig);
            /* A launcher can exit with children already waiting to be reaped.
             * There will be no further exit to wake init for those children. */
            if (p->state==ZOMBIE && !process_find(p->pid)) notify_parent(p);
        }
    }
    if (exited) notify_parent(exited);
    vm_release(t->vm); t->vm = NULL;
    if (t->tid != t->pid || t->nt_child) t->state = UNUSED;
    if (last && t->pid == 1) {
        strace_summary();
        if (volume_sync(true)) { logstr("[volume] flush failed\n"); status=1; }
        logstr("[init] status="); number(status); logstr(" ticks="); number(ticks);
        logstr(" timer switches="); number(preemptions); putc('\n');
        halt(status);
    }
}
/* Terminate the entire thread group. Release the leader last
 * so that waitpid observes completed teardown even with sleeping workers. */
static void end_group(int pid,int status,u32 code) {
    for (int i=0;i<MAX_TASK;i++) {
        Task *t=&tasks[i];
        if (t->pid==pid && t->tid!=pid && t->state!=UNUSED && t->state!=ZOMBIE) finish_code(t,status,code);
    }
    Task *leader=task_find(pid);
    if (leader && leader->state!=ZOMBIE) finish_code(leader,status,code);
}
void process_abort(int pid,unsigned sig) { end_group(pid,sig,sig); }
void process_terminate(int pid,u32 code) { end_group(pid,(code&255)<<8,code); }
void task_exit(int code, bool group) {
    /* NT handles keep the full DWORD. waitpid sees the POSIX low byte. */
    if (group) for (int i = 0; i < MAX_TASK; ++i) {
        Task *t = &tasks[i];
        if (t != current && t->pid == current->pid && t->state != UNUSED && t->state != ZOMBIE)
            finish_code(t, (code & 255) << 8,code);
    }
    finish_code(current, (code & 255) << 8,code);
}

void task_fault(unsigned sig) {
    if (current->abi==WINDOWS || current->actions[sig-1].handler <= 1 ||
        (current->sigmask & (1ull << (sig-1)))) process_abort(current->pid,sig);
    else send_signal(current->tid, sig);
}
#ifndef __aarch64__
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
    SignalInfo info;
    u8 fp[512];
};
_Static_assert(offsetof(struct SigFrame,uc.regs) == 48 && offsetof(struct SigFrame,info) == 312,
               "Linux rt_sigframe layout");
#endif
static void deliver(void) {
    u64 pending = current->pending & ~current->sigmask;
    if (!pending) return;
    unsigned idx = __builtin_ctzll(pending);
    u64 bit = 1ull << idx;
    current->pending &= ~bit;
#ifndef __aarch64__
    if (current->abi==WINDOWS && idx==1 && current->vm->console_handler) {
        nt_interrupt_console();
        if (nt_thread(current->vm->console_handler,0,current->vm->thread_start)>0) return;
    }
    if (current->abi==WINDOWS) { process_abort(current->pid,idx+1); return; }
#endif
    Action a = current->actions[idx];
    if (a.handler == 1 || (!a.handler && (idx==16 || idx==27))) return;
    if (!a.handler || idx == 8) { process_abort(current->pid,idx+1); return; }
    /* Run the handler under the temporary mask, but restore the mask from
     * before sigsuspend when the handler returns. */
    u64 restore=current->sigmask;
    if (current->state==WAIT_SIGNAL) {
        restore=current->wait_key;
        current->state=READY;
    }
    SignalInfo info={.signo=idx+1,.pid=current->sender[idx]};
    if (idx==16 && current->child_status>=0) {
        int status=current->child_status;
        info.uid=current->child_uid;
        info.code=(status&127)?2:1; /* CLD_KILLED or CLD_EXITED */
        info.status=(status&127)?status&127:status>>8;
    }
#ifdef __aarch64__
    arm_deliver(idx,&a,restore,&info);
}
#else
    Frame *f = &current->frame;
    struct SigFrame sf = {0};
    /* Keep the red zone intact and align the FXSAVE area to 64 bytes. */
    u64 fp = (f->rsp - 128 - sizeof(sf.fp)) & ~63ull;
    u64 sp = fp - offsetof(struct SigFrame,fp);
    sf.restorer = a.restorer;
    sf.uc.flags = 6;
    sf.uc.stack_flags = 2;
    sf.uc.mask = restore;
    sf.uc.regs = (struct SigContext){
        f->r8,f->r9,f->r10,f->r11,f->r12,f->r13,f->r14,f->r15,f->rdi,f->rsi,
        f->rbp,f->rbx,f->rdx,f->rax,f->rcx,f->rsp,f->rip,f->flags,
        0x23,0,0,0x1b,f->error,f->vector,restore,0,fp,{0}
    };
    memcpy(sf.fp,current->fp,sizeof(sf.fp));
    sf.info = info;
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
        process_abort(current->pid,11); return;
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
#endif
Frame *schedule(bool timer) {
    vfs_reclaim();
    Task *previous = current;
    int start = current - tasks;
    if (rotate || timer || current->state != READY) ++start;
    rotate = false;
    for (;;) {
        sample_load();
#ifndef __aarch64__
        scm_tick();
        if (tasks[0].state==WAIT_SHUTDOWN && !scm_shutdown()) finish_code(tasks,tasks[0].status,tasks[0].status);
#endif
        for (int i = 0; i < MAX_TASK; ++i) {
            Task *t = &tasks[(start + i) % MAX_TASK];
            if (t->state!=UNUSED && t->alarm && t->alarm<=ticks) {
                t->alarm=0;
                send_signal(t->tid,14);
            }
#ifndef __aarch64__
            if (t->state>ZOMBIE && t->abi==WINDOWS && (t->pending & ~t->sigmask & 2)) {
                current=t;
                deliver();
            }
#endif
            if (t->state==IO_WAIT && t->wake_at<=ticks) {
                t->frame.rip-=SYSCALL_SIZE;
                task_wake(t,t->frame.rax);
            } else if (t->state > ZOMBIE && t->wake_at && t->wake_at <= ticks)
                task_wake(t, t->state == FUTEX ? -E_TIMEDOUT : t->state == SLEEPING ? 0 : 0x102);
            if (t->suspended) continue;
            if (t->state==WAIT_SIGNAL) {
                if (!(t->pending & ~t->sigmask)) continue;
            } else if (t->state!=READY) continue;
            current = t;
            deliver();
            if (t->state != READY) continue;
            if (t->frame.rip >= USER_TOP || t->frame.rsp >= USER_TOP) { process_abort(t->pid,11); continue; }
            if (timer && current != previous) ++preemptions;
            arch_activate(t->vm, t->fs, t->gs);
            return &t->frame;
        }
        arch_idle();
    }
}
