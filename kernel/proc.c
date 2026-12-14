#include "kernel.h"

/* Resolve process entries by ID on every lookup and read. No cached Node
 * contains a Task pointer, which would outlive the task slot on exit. */
static const struct Entry { const char *name; enum NodeKind kind; } entries[]={
    {"cmdline",PROC},{"comm",PROC},{"cwd",SYMLINK},{"exe",SYMLINK},{"root",SYMLINK},
    {"fd",DIRECTORY},{"fdinfo",DIRECTORY},{"task",DIRECTORY},{"status",PROC},{"stat",PROC},
    {"statm",PROC},{"io",PROC},{"maps",PROC},{"mounts",MOUNTS},{"mountinfo",PROC},{"net",SYMLINK}
};
void proc_init(void) {
    const char *dirs[]={"/proc/net","/proc/sys","/proc/sys/kernel","/proc/sys/vm","/proc/sys/fs"};
    for (unsigned i=0;i<COUNT(dirs);i++) vfs_pseudo(dirs[i],DIRECTORY,NULL,0);
    const char *files[]={"/proc/stat","/proc/uptime","/proc/loadavg","/proc/cmdline","/proc/vmstat"};
    for (unsigned i=0;i<COUNT(files);i++) vfs_pseudo(files[i],PROC,NULL,0);
    vfs_pseudo("/proc/self",SYMLINK,NULL,0);
    vfs_pseudo("/proc/thread-self",SYMLINK,NULL,0);
    vfs_pseudo("/proc/mounts",SYMLINK,"self/mounts",11);
    vfs_pseudo("/proc/net/dev",NETDEV,NULL,0);
    vfs_pseudo("/proc/net/route",ROUTES,NULL,0);
    vfs_pseudo("/proc/meminfo",MEMINFO,NULL,0);
    vfs_pseudo("/proc/tasks",PROCS,NULL,0);
    vfs_pseudo("/sys/kernel/free_pages",FREE_PAGES,NULL,0);
    const struct { const char *path,*text; } filesystems[]={
        {"/proc/version","Linux version 6.1.0-sf " ARCH_NAME "\n"},{"/sys/kernel/arch",ARCH_NAME "\n"},
        {"/proc/sys/kernel/hostname","sf\n"},{"/proc/sys/kernel/ostype","Linux\n"},
        {"/proc/sys/kernel/osrelease","6.1.0-sf\n"},{"/proc/sys/kernel/version","SF kernel\n"},
        {"/proc/sys/kernel/pid_max","2147483647\n"},{"/proc/sys/kernel/cap_last_cap","40\n"},
        {"/proc/filesystems","nodev\tproc\nnodev\tsysfs\nnodev\tdevtmpfs\nnodev\tdevpts\nnodev\ttmpfs\n\text4\n"
#ifndef __aarch64__
        "\text2\n\tvfat\n"
#endif
        },{"/proc/swaps","Filename\t\t\tType\t\tSize\t\tUsed\t\tPriority\n"},{"/proc/modules",""}
    };
    for (unsigned i=0;i<COUNT(filesystems);i++)
        vfs_pseudo(filesystems[i].path,REGULAR,filesystems[i].text,strlen(filesystems[i].text));
}
static int decimal(const char **path) {
    const char *s=*path;
    if (*s<'0' || *s>'9' || (*s=='0' && s[1]>='0' && s[1]<='9')) return -1;
    u64 n=0;
    while (*s>='0' && *s<='9') {
        n=n*10+*s++-'0'; if (n>INT32_MAX) return -1;
    }
    if (*s && *s!='/') return -1;
    *path=s; return n;
}
static Task *parse(const char *path,const char **leaf) {
    const char *p=path+6;
    int id=decimal(&p);
    if (id<=0 || !current) return NULL;
    Task *t=task_find(id);
    if (!t || t->state==ZOMBIE) t=process_find(id);
    if (!t || !t->files || !t->vm) return NULL;
    if (starts(p,"/task/")) {
        p+=6;
        Task *thread=task_find(decimal(&p));
        if (!thread || thread->state==ZOMBIE || thread->pid!=t->pid) return NULL;
        t=thread;
    }
    *leaf=*p?p+1:p;
    return t;
}
static int descriptor(Task *t,const char *name) {
    const char *p=name+(starts(name,"fd/")?3:7);
    int fd=decimal(&p);
    return (unsigned)fd<MAX_FD && !*p && t->files->slot[fd]?fd:-1;
}
Node *proc_lookup(const char *path,Node *cached) {
    const char *name;
    Task *t=parse(path,&name); if (!t) return NULL;
    enum NodeKind kind=DIRECTORY;
    if (starts(name,"fd/") || starts(name,"fdinfo/")) {
        if (descriptor(t,name)<0) return NULL;
        kind=name[2]=='/'?SYMLINK:PROC;
    } else if (*name) {
        unsigned i=0;
        while (i<COUNT(entries) && !equal(entries[i].name,name)) i++;
        if (i==COUNT(entries)) return NULL;
        kind=entries[i].kind;
    }
    if (cached) return cached;
    Node *n=vfs_pseudo(path,kind,NULL,0);
    if (n) n->transient=n->recent=true;
    return n;
}
int proc_link(const Node *node,char *out) {
    if (equal(node->path,"/proc/self")) return kformat(out,PATH_MAX,"%d",current->pid);
    if (equal(node->path,"/proc/thread-self")) return kformat(out,PATH_MAX,"%d/task/%d",current->pid,current->tid);
    const char *name;
    Task *t=parse(node->path,&name); if (!t) return -E_NOENT;
    if (equal(name,"exe")) return kformat(out,PATH_MAX,"%s",t->name);
    if (equal(name,"cwd")) return kformat(out,PATH_MAX,"%s",t->cwd);
    if (equal(name,"root")) return kformat(out,PATH_MAX,"/");
    if (equal(name,"net")) return kformat(out,PATH_MAX,"/proc/net");
    if (!starts(name,"fd/")) return -E_INVAL;
    int fd=descriptor(t,name); if (fd<0) return -E_NOENT;
    Object *o=t->files->slot[fd];
    if (o->type==FILE_OBJ) return kformat(out,PATH_MAX,"%s",*o->node->path?o->node->path:"(deleted)");
    if (o->type==SOCK_OBJ) return kformat(out,PATH_MAX,"socket:[%lu]",o->pos);
    return kformat(out,PATH_MAX,"%s",o->type==PIPE_OBJ?"pipe:[0]":"anon_inode:[sf]");
}
static int list_ids(int pid,u64 *off,char *name,u64 *ino,u8 *kind) {
    while (*off<MAX_TASK) {
        Task *t=task_at((*off)++);
        if (!t || (pid?t->pid!=pid:t!=process_find(t->pid))) continue;
        unsigned id=pid?t->tid:t->pid;
        *ino=0x100000000ull+id; *kind=4;
        return kformat(name,256,"%u",id);
    }
    return 0;
}
int proc_pid_item(u64 *off,char *name,u64 *ino,u8 *kind) { return list_ids(0,off,name,ino,kind); }
int proc_item(const Node *dir,u64 *off,char *name,u64 *ino,u8 *kind) {
    const char *leaf;
    Task *t=parse(dir->path,&leaf); if (!t) return -E_NOENT;
    if (equal(leaf,"task")) return list_ids(t->pid,off,name,ino,kind);
    if (*leaf) {
        while (*off<MAX_FD && !t->files->slot[*off]) (*off)++;
        if (*off>=MAX_FD) return 0;
        *kind=equal(leaf,"fd")?10:8;
        kformat(name,256,"%lu",*off);
    } else {
        if (*off>=COUNT(entries)) return 0;
        enum NodeKind type=entries[*off].kind;
        *kind=type==SYMLINK?10:type==DIRECTORY?4:8;
        strcopy(name,256,entries[*off].name);
    }
    *ino=((u64)t->tid<<16)+1+(*off)++;
    return strlen(name);
}
static unsigned task_count(int pid,bool runnable) {
    unsigned count=0;
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (t && (!pid || t->pid==pid) && (!runnable || (t->state==READY && !t->suspended))) count++;
    }
    return count;
}
static int global_info(const char *path,char *out,size_t size) {
    u64 idle=0,user=0;
#ifndef __aarch64__
    idle=idle_time/(10000000/HZ); user=user_time/(10000000/HZ);
#endif
    u64 now=uptime_ticks(),system=now>user+idle?now-user-idle:0;
    if (equal(path,"/proc/uptime")) return kformat(out,size,"%lu.%02lu %lu.%02lu\n",now/HZ,now%HZ,idle/HZ,idle%HZ);
    if (equal(path,"/proc/loadavg")) return kformat(out,size,"%u.%02u %u.%02u %u.%02u %u/%u %d\n",
        load_average[0]/100,load_average[0]%100,load_average[1]/100,load_average[1]%100,
        load_average[2]/100,load_average[2]%100,task_count(0,true),task_count(0,false),last_task_id());
    if (equal(path,"/proc/cmdline")) {
        Node *cfg=external_root?lookup("/.sfroot",false):NULL;
        return kformat(out,size,"%s\n",cfg?(const char *)cfg->data:"");
    }
    if (equal(path,"/proc/vmstat")) return kformat(out,size,"nr_free_pages %zu\n",free_pages());
    return kformat(out,size,"cpu  %lu 0 %lu %lu 0 0 0 0 0 0\ncpu0 %lu 0 %lu %lu 0 0 0 0 0 0\n"
                   "ctxt %lu\nbtime %lu\nprocesses %d\nprocs_running %u\nprocs_blocked %u\n",
                   user,system,idle,user,system,idle,preemptions,boot_time,last_task_id(),task_count(0,true),0u);
}
int proc_read(const Node *node,char *out,size_t size) {
    if (!node->transient) return global_info(node->path,out,size);
    const char *name;
    Task *t=parse(node->path,&name); if (!t) return -E_SRCH;
    Vm *vm=t->vm;
    if (equal(name,"maps")) return memory_info(out,size,vm);
    if (equal(name,"cmdline")) { memcpy(out,t->cmdline,t->cmdlen); return t->cmdlen; }
    if (equal(name,"comm")) return kformat(out,size,"%s\n",t->comm);
    if (equal(name,"mountinfo")) return mount_list(out,true);
    if (starts(name,"fdinfo/")) {
        int fd=descriptor(t,name); if (fd<0) return -E_NOENT;
        Object *o=t->files->slot[fd];
        return kformat(out,size,"pos:\t%lu\nflags:\t0%o\n",o->pos,o->flags|((unsigned)(t->files->cloexec>>fd&1)<<19));
    }
    if (equal(name,"io")) return kformat(out,size,"rchar: %lu\nwchar: %lu\nsyscr: %lu\nsyscw: %lu\n",
        vm->io.read_bytes,vm->io.write_bytes,vm->io.reads,vm->io.writes);
    if (equal(name,"statm")) return kformat(out,size,"%zu %zu %zu 0 0 %zu 0\n",vm->mapped,vm->mapped,
                                           vm->mapped-vm->private_pages,vm->private_pages);
    unsigned threads=task_count(t->pid,false);
    char state=t->suspended?'T':t->state==READY?'R':'S';
    if (equal(name,"stat")) {
        ConsoleSession session=tty_session(t);
        unsigned tty=session.pgid?0x401+t->tty:0;
        if (session.pty && t->files->slot[0] && t->files->slot[0]->type==FILE_OBJ) tty=t->files->slot[0]->node->rdev;
        return kformat(out,size,"%d (%s) %c %d %d %d %u %d 0 0 0 0 0 %lu %lu 0 0 20 0 %u 0 %lu %zu %zu "
                       "18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n",
                       t->tid,t->comm,state,t->ppid,t->pgid,t->sid,tty,session.pgid,
                       vm->user_time/(10000000/HZ),vm->kernel_time/(10000000/HZ),threads,vm->created,
                       vm->mapped*4096,vm->mapped);
    }
    Credentials *c=&t->cred;
    char groups[400]={0}; size_t pos=0;
    for (unsigned i=0;i<c->ngroups;i++) pos+=kformat(groups+pos,sizeof(groups)-pos,"%u ",c->groups[i]);
    return kformat(out,size,"Name:\t%s\nUmask:\t%04o\nState:\t%c (%s)\nTgid:\t%d\nPid:\t%d\nPPid:\t%d\nTracerPid:\t0\n"
                   "Uid:\t%u\t%u\t%u\t%u\nGid:\t%u\t%u\t%u\t%u\nFDSize:\t%d\nGroups:\t%s\n"
                   "CapInh:\t0000000000000000\nCapPrm:\t%016x\nCapEff:\t%016x\nCapBnd:\t%016x\nNoNewPrivs:\t%u\n"
                   "VmPeak:\t%zu kB\nVmSize:\t%zu kB\nVmHWM:\t%zu kB\nVmRSS:\t%zu kB\nThreads:\t%u\n"
                   "SigPnd:\t%016lx\nSigBlk:\t%016lx\nCpus_allowed:\t1\nCpus_allowed_list:\t0\n",
                   t->comm,t->umask,state,state=='R'?"running":state=='T'?"stopped":"sleeping",t->pid,t->tid,t->ppid,
                   c->uid[0],c->uid[1],c->uid[2],c->uid[1],c->gid[0],c->gid[1],c->gid[2],c->gid[1],MAX_FD,groups,
                   c->permitted,c->effective,ID_CAPS,c->no_new_privs,
                   vm->peak_mapped*4,vm->mapped*4,vm->peak_mapped*4,vm->mapped*4,threads,t->pending,t->sigmask);
}
