#include "kernel.h"
#include "nt_files.h"

int task_pdeath_sig(int);
int task_set_pdeath_sig(int,int);

/* x86-64 Linux syscall register order: rdi, rsi, rdx, r10, r8, r9. */
struct Timespec { i64 sec, nsec; };
struct Stat {
#ifdef __aarch64__
    u64 dev,ino;
    u32 mode,nlink,uid,gid;
    u64 rdev,pad,size;
    u32 blksize,pad2;
    u64 blocks;
    struct Timespec times[3];
    u64 unused;
#else
    u64 dev, ino, nlink;
    u32 mode, uid, gid, pad;
    u64 rdev, size, blksize, blocks;
    struct Timespec times[3];
    u64 unused[3];
#endif
};
static int path_flags(int dirfd, u64 ptr, char *path,bool follow) {
    char src[PATH_MAX];
    if (!userstr(src, sizeof(src), ptr)) return -E_FAULT;
    if (!*src) return -E_NOENT;
    const char *base=current->cwd;
    if (*src != '/' && dirfd != -100) {
        Object *dir = object(dirfd, FILE_OBJ);
        if (!dir) return -E_BADF;
        if (dir->node->kind != DIRECTORY) return -E_NOTDIR;
        if (!*dir->node->path) return -E_NOENT;
        base=dir->node->path;
    }
    return resolve_path(base,src,path,follow);
}
static int path_at(int dirfd,u64 ptr,char *path) { return path_flags(dirfd,ptr,path,true); }
static int openat(int dir, u64 src, int flags,int mode) {
    char path[PATH_MAX];
    int rc = path_flags(dir,src,path,!(flags&0x20000) && (flags&192)!=192);
    if (rc) return rc;
    Node *n=lookup(path,false);
    if (n && n->kind==SYMLINK && !(flags&0x200000)) return -40;
    bool create=!n && (flags&64);
    int fd=open_file(path,flags,false);
    if (fd>=0 && create) {
        n=object(fd,FILE_OBJ)->node;
        if (n->disk) rc=vfs_setattr(n,CHMOD,mode&~current->umask,0);
        else n->mode=0100000|(mode&0777&~current->umask);
        if (rc) { close_fd(fd); return rc; }
    }
    return fd;
}
static int stat_node(Node *node, u64 dst) {
    if (!node) return -E_NOENT;
    struct Stat st = {.dev=1, .ino=(u64)node / sizeof(Node), .nlink=!!*node->path, .mode=node->mode,
                      .size=node->size, .blksize=4096, .blocks=(node->size + 511)/512};
    if (node->disk) { st.ino=node->ino; st.nlink=node->links; }
    st.dev=fs_device(node); st.rdev=node->rdev;
    if (node->kind==BLOCKDEV) st.size=st.blocks=0;
    st.uid=node->uid; st.gid=node->gid;
    st.times[0].sec=node->atime; st.times[1].sec=st.times[2].sec=node->mtime;
    return copyout(dst, &st, sizeof(st)) ? 0 : -E_FAULT;
}
static int stat_fd(int fd,u64 dst) {
    Object *mem=object(fd,MEMFD_OBJ);
    if (mem) {
        size_t size=((Memfd *)mem->private)->size;
        struct Stat st={.dev=4,.ino=fd,.nlink=0,.mode=0100600,.blksize=PAGE,.size=size,.blocks=(size+511)/512};
        return copyout(dst,&st,sizeof(st))?0:-E_FAULT;
    }
    Object *o=object(fd,FILE_OBJ);
    if (o) return stat_node(o->node,dst);
    Object *pipe=object(fd,PIPE_OBJ),*sock=object(fd,SOCK_OBJ);
    if (!pipe && !sock) return -E_BADF;
    struct Stat st={.dev=3,.ino=(u64)(pipe?(void *)pipe->pipe:sock->private),.nlink=1,
                    .mode=pipe?0010600:0140600,.blksize=4096};
    return copyout(dst,&st,sizeof(st))?0:-E_FAULT;
}
static int stat_at(int fd, u64 src, u64 dst,int flags) {
    char path[PATH_MAX];
    int rc = path_flags(fd,src,path,!(flags&256));
    return rc ? rc : stat_node(lookup(path, false), dst);
}
static int statfs(Node *n,u64 dst) {
    if (!n) return -E_NOENT;
    StatFs st={.type=0x858458f6,.bsize=PAGE,.frsize=PAGE,.fsid=1,.namelen=PATH_MAX-1,.flags=33};
    if (n->disk) {
        int rc=volume_stats(&st); if (rc) return rc;
    } else if (equal(n->path,"/proc") || starts(n->path,"/proc/")) st.type=0x9fa0;
    else if (n->kind==PTS || equal(n->path,"/dev/pts")) st.type=0x1cd1;
    else if (equal(n->path,"/sys") || starts(n->path,"/sys/")) st.type=0x62656572;
    else if (n->tmpfs || equal(n->path,"/dev") || starts(n->path,"/dev/")) {
        st.type=0x01021994; st.flags=32; st.blocks=st.bfree=st.bavail=free_pages();
    } else if (equal(n->path,"/disk") || starts(n->path,"/disk/")) st.type=0xef53;
    else if (equal(n->path,"/fat") || starts(n->path,"/fat/")) st.type=0x4d44;
    return copyout(dst,&st,sizeof(st))?0:-E_FAULT;
}
static int statx(int fd,u64 name,unsigned flags,u64 ptr) {
    char path[PATH_MAX],first;
    Node *n;
    u32 anon_mode=0; u64 anon_size=0;
    if ((flags&4096) && (!name || (copyin(&first,name,1) && !first))) {
        Object *o=object(fd,FILE_OBJ);
        if (o) n=o->node;
        else {
            /* AT_EMPTY_PATH also covers anonymous files, which have no Node.
             * glibc's fstat uses statx, so memfd/pipe/socket must answer. */
            Object *mem=object(fd,MEMFD_OBJ),*pipe=object(fd,PIPE_OBJ),*sock=object(fd,SOCK_OBJ);
            if (!mem && !pipe && !sock) return -E_BADF;
            anon_mode=mem?0100600:pipe?0010600:0140600;
            anon_size=mem?((Memfd *)mem->private)->size:0;
            n=NULL;
        }
    } else {
        int rc=path_flags(fd,name,path,!(flags&256)); if (rc) return rc;
        n=lookup(path,false); if (!n) return -E_NOENT;
    }
    struct {
        u32 mask,blksize; u64 attr; u32 links,uid,gid; u16 mode,pad;
        u64 ino,size,blocks,supported; struct Timespec atime,btime,ctime,mtime;
        u32 rmajor,rminor,major,minor; u64 reserved[14];
    } st={.mask=0x7ff,.blksize=4096,.minor=1};
    if (n) {
        st.links=n->disk?n->links:!!*n->path; st.mode=n->mode; st.uid=n->uid; st.gid=n->gid;
        st.ino=n->disk?n->ino:(u64)n/sizeof(*n); st.size=n->size; st.blocks=(n->size+511)/512;
        st.minor=n->disk?2:1;
        st.atime=(struct Timespec){n->atime,0}; st.ctime=(struct Timespec){n->mtime,0}; st.mtime=(struct Timespec){n->mtime,0};
        st.rmajor=n->rdev>>8; st.rminor=n->rdev&255;
        st.major=fs_device(n)>>8; st.minor=fs_device(n)&255;
        if (n->kind==BLOCKDEV) st.size=st.blocks=0;
    } else {
        st.mode=anon_mode; st.ino=fd; st.size=anon_size; st.blocks=(anon_size+511)/512;
        st.uid=current->cred.uid[0]; st.gid=current->cred.gid[0];
    }
    return copyout(ptr,&st,sizeof(st))?0:-E_FAULT;
}
static i64 seek(int fd, i64 offset, int whence) {
    Object *o = object(fd, FILE_OBJ);
    if (object(fd,PIPE_OBJ) || object(fd,SOCK_OBJ) || (o && is_tty(o->node))) return -E_SPIPE;
    if (!o) o=object(fd,MEMFD_OBJ);
    if (!o) return -E_BADF;
    u64 size=o->type==MEMFD_OBJ?((Memfd *)o->private)->size:o->node->size;
    u64 base = whence == 1 ? o->pos : whence == 2 ? size : 0;
    if ((unsigned)whence > 2 || (offset < 0 && 0ull - offset > base) || (i64)(base + offset) < 0) return -E_INVAL;
    return o->pos = base + offset;
}
static i64 vector_io(int fd, u64 vec, int n, bool write) {
    if ((unsigned)n > 1024) return -E_INVAL;
    Object *sock=object(fd,SOCK_OBJ);
    if (sock) return socket_vector(sock,vec,n,write);
    i64 total = 0;
    for (int i = 0; i < n; ++i) {
        struct { u64 base, len; } v;
        if (!copyin(&v, vec+i*sizeof(v), sizeof(v))) return total ? total : -E_FAULT;
        i64 rc = write ? file_write(fd, v.base, v.len, NULL) : file_read(fd, v.base, v.len, NULL);
        /* Do not restart a readv/writev after transferring an earlier vector.
         * A retried syscall would repeat the bytes already consumed. */
        if (current->state==IO_WAIT) {
            if (!total) return rc;
            current->state=READY; current->wake_at=0;
            break;
        }
        if (rc < 0) return total ? total : rc;
        total += rc;
        if ((u64)rc < v.len) break;
    }
    return total;
}
static int getdents(int fd, u64 dst, size_t size) {
    Object *dir = object(fd, FILE_OBJ);
    if (!dir) return -E_BADF;
    if (dir->node->kind != DIRECTORY) return -E_NOTDIR;
    size_t used = 0;
    for (;;) {
        struct PACKED { u64 ino, offset; u16 len; u8 type; char name[264]; } d = {0};
        u64 off=dir->pos,ino;
        int rc=vfs_item(dir->node,&off,d.name,&ino,&d.type);
        if (rc<0) return rc;
        if (!rc) break;
        d.ino=ino; d.offset=off;
        d.len = ROUND(20 + strlen(d.name), 8ull);
        if (d.len > size - used) return used ? (int)used : -E_INVAL;
        if (!copyout(dst+used, &d, d.len)) return -E_FAULT;
        dir->pos=d.offset; used += d.len;
    }
    return used;
}
static u64 permissions(int prot) {
    if (!(prot & 7)) return NOACCESS | NX;
    return (prot & 2 ? RW : 0) | (prot & 4 ? 0 : NX);
}
#define MAP_LIMIT (128ull*1024*1024)
static VmRegion *empty_region(Vm *vm) {
    for (unsigned i=0;i<COUNT(vm->regions);i++) if (!vm->regions[i].base) return vm->regions+i;
    return NULL;
}
/* Regions hold the backing file even after close(). Split a mapping when a
 * hole is punched in the middle, keeping the right-hand file offset. */
int linux_sync_views(Task *owner,u64 begin,u64 end,bool remove) {
    Vm *vm=owner->vm;
    for (unsigned i=0;i<COUNT(vm->regions);i++) {
        VmRegion *r=vm->regions+i;
        u64 limit=r->base+r->size;
        if (!r->section || r->base>=end || limit<=begin) continue;
        u64 lo=begin>r->base?begin:r->base,hi=MIN(end,limit);
        if (r->protection&2) {
            int rc=section_flush(owner,r->section->section,r->offset+lo-r->base,r->offset+hi-r->base);
            if (rc) return rc;
        }
        if (!remove) continue;
        if (lo==r->base && hi==limit) {
            object_put(r->section); *r=(VmRegion){0};
        } else if (lo==r->base) {
            r->offset+=hi-lo; r->base=hi; r->size=limit-hi;
        } else {
            if (hi<limit) {
                VmRegion *right=empty_region(vm);
                if (!right) return -E_NOMEM;
                *right=*r; right->section->refs++;
                right->offset+=hi-r->base; right->base=hi; right->size=limit-hi;
            }
            r->size=lo-r->base;
        }
    }
    return 0;
}
static int unmap(u64 addr,u64 len) {
    if (addr%PAGE || !len || addr>=USER_TOP || len>USER_TOP-addr) return -E_INVAL;
    int rc=linux_sync_views(current,addr,addr+ROUND(len,PAGE),true);
    if (!rc) vm_unmap(current->vm,addr,len);
    return rc;
}
static i64 mmap(u64 addr, u64 len, int prot, int flags, int fd, u64 off) {
    bool shared=(flags&15)==1;
    if (!len || len>MAP_LIMIT || off%PAGE || (!shared && (flags&15)!=2)) return -E_INVAL;
    Object *mem=(flags&32)?NULL:object(fd,MEMFD_OBJ);
    if (!policy_memory(permissions(prot))) return -E_ACCES;
    Vm *vm = current->vm;
    bool fixed = flags & 0x100010;
    if (fixed && (!addr || addr % PAGE)) return -E_INVAL;
    if (!fixed) addr = vm->next;
    if (mem) {
        Memfd *file=mem->private;
        if (off>=file->size || len>ROUND(file->size,PAGE)-off) return -E_INVAL;
        if (flags&16) { int rc=unmap(addr,len); if (rc) return rc; }
        u64 *pages=file->pages+off/PAGE;
        if (shared) {
            if (!vm_map_pages(vm,addr,pages,ROUND(len,PAGE)/PAGE,permissions(prot)|SHARED)) return -E_NOMEM;
        } else {
            if (!vm_map(vm,addr,len,NX)) return -E_NOMEM;
            for (u64 i=0;i<len;i+=PAGE) vm_put(vm,addr+i,phys(pages[i/PAGE]),PAGE);
            vm_protect(vm,addr,len,permissions(prot));
        }
        if (!fixed) vm->next+=ROUND(len,PAGE);
        return addr;
    }
    Object *o = NULL;
    if (!(flags & 32)) {
        o = object(fd, FILE_OBJ);
        if (!o || (o->flags&3)==1 || !node_load(o->node)) return -E_BADF;
    }
    if (shared && o && (prot&2) && ((o->flags&3)!=2 || (o->node->disk && !permitted(DISK_WRITE)))) return -E_ACCES;
    if (flags&16) { int rc=unmap(addr,len); if (rc) return rc; }
    if (shared) {
        if (o && (off>=o->node->size || len>ROUND(o->node->size,PAGE)-off)) return -E_INVAL;
        VmRegion *r=empty_region(vm);
        if (!r) return -E_NOMEM;
        u64 size=o?MIN(o->node->size,off+ROUND(len,PAGE)):len;
        if (!o) off=0;
        Object *obj=kmalloc(sizeof(*obj));
        if (!obj) return -E_NOMEM;
        *obj=(Object){.type=SECTION_OBJ,.refs=1,.section=section_create(o,size,prot)};
        if (!obj->section || !vm_map_pages(vm,addr,obj->section->pages+off/PAGE,ROUND(len,PAGE)/PAGE,permissions(prot)|SHARED)) {
            object_put(obj); return -E_NOMEM;
        }
        obj->section->posix=true;
        *r=(VmRegion){.base=addr,.size=ROUND(len,PAGE),.offset=off,.section=obj,.protection=prot};
        if (!fixed) vm->next+=r->size;
        return addr;
    }
    if (!vm_map(vm, addr, len, o ? NX : permissions(prot))) return -E_NOMEM;
    if (o && off < o->node->size) vm_put(vm, addr, o->node->data+off, MIN(len, o->node->size-off));
    if (o) vm_protect(vm,addr,len,permissions(prot));
    if (!fixed) vm->next += ROUND(len, PAGE);
    return addr;
}
static u64 brk(u64 end) {
    Vm *vm = current->vm;
    if (end < vm->brk_base || end - vm->brk_base > MAP_LIMIT) return vm->brk;
    u64 from = ROUND(vm->brk, PAGE), to = ROUND(end, PAGE);
    if (to > from && !vm_map(vm, from, to - from, RW | NX)) return vm->brk;
    if (to < from) vm_unmap(vm, to, from - to);
    return vm->brk = end;
}
static i64 remap(u64 old,u64 size,u64 len,unsigned flags,u64 dest) {
    Vm *vm=current->vm;
    if (!size || !len || size>MAP_LIMIT || len>MAP_LIMIT || old%PAGE || (flags&~3u)) return -E_INVAL;
    size=ROUND(size,PAGE); len=ROUND(len,PAGE);
    u64 prot;
    if (!vm_flags(vm,old,&prot) || !vm_check(vm,old,size,0)) return -E_FAULT;
    if (prot&SHARED) return -E_OPNOTSUPP;
    if (!(flags&2)) {
        if (len<=size) { vm_unmap(vm,old+len,size-len); return old; }
        if (vm_map(vm,old+size,len-size,prot)) {
            if (old+size==vm->next) vm->next=old+len;
            return old;
        }
        if (!(flags&1)) return -E_NOMEM;
        dest=vm->next;
    } else {
        if (!(flags&1) || dest%PAGE || dest>=USER_TOP-len || (dest<old+size && old<dest+len)) return -E_INVAL;
        int rc=unmap(dest,len); if (rc) return rc;
    }
    if (!vm_map(vm,dest,len,prot)) return -E_NOMEM;
    if (!vm_put(vm,dest,(void *)old,MIN(len,size))) { vm_unmap(vm,dest,len); return -E_FAULT; }
    if (!(flags&2)) vm->next+=len;
    vm_unmap(vm,old,size); return dest;
}
int copy_strings(u64 vec, char out[][ARG_SIZE]) {
    if (!vec) return 0;
    for (int i = 0; i <= MAX_ARGS; ++i) {
        u64 ptr;
        if (!copyin(&ptr, vec+i*8, 8)) return -E_FAULT;
        if (!ptr) return i;
        if (i == MAX_ARGS) return -E_2BIG;
        if (!userstr(out[i], ARG_SIZE, ptr)) return vm_check(current->vm,ptr,ARG_SIZE,0)?-E_2BIG:-E_FAULT;
    }
    return -E_2BIG;
}
static int execve(u64 path, u64 argv, u64 envp) {
    char name[PATH_MAX],src[PATH_MAX];
    if (!userstr(src,sizeof(src),path)) return -E_FAULT;
    int rc = *src && src[1]==':' && (src[2]=='/' || src[2]=='\\') ? win_path(src,name) :
             resolve_path(current->cwd,src,name,true);
    if (rc) return rc;
    Args *args=kmalloc(sizeof(*args));
    if (!args) return -E_NOMEM;
    args->argc = copy_strings(argv, args->argv);
    args->envc = copy_strings(envp, args->env);
    rc=args->argc<0?args->argc:args->envc<0?args->envc:exec_image(name,args);
    kfree(args);
    return rc;
}
static int sigaction(unsigned sig, u64 act, u64 old, size_t size) {
    if (sig == 0 || sig > 64 || sig == 9 || sig == 19 || size != 8) return -E_INVAL;
    Action *a = &current->actions[sig-1], new;
    if (act && !copyin(&new, act, sizeof(new))) return -E_FAULT;
    if (old && !copyout(old, a, sizeof(*a))) return -E_FAULT;
    if (act) {
        *a = new;
        if (a->handler==1 || (!a->handler && (sig==17 || sig==28))) current->pending&=~(1ull<<(sig-1));
    }
    return 0;
}
static int sigmask(int how, u64 ptr, u64 old, size_t size) {
    u64 mask;
    if (size != 8) return -E_INVAL;
    if (ptr && !copyin(&mask, ptr, 8)) return -E_FAULT;
    if (old && !copyout(old, &current->sigmask, 8)) return -E_FAULT;
    if (!ptr) return 0;
    if (how == 0) current->sigmask |= mask;
    else if (how == 1) current->sigmask &= ~mask;
    else if (how == 2) current->sigmask = mask;
    else return -E_INVAL;
    current->sigmask &= ~((1ull << 8) | (1ull << 18));
    return 0;
}
static int timeout(u64 src, bool absolute, bool realtime, u64 *deadline) {
    struct Timespec ts;
    if (!copyin(&ts, src, sizeof(ts))) return -E_FAULT;
    if (ts.sec < 0 || ts.sec > INT32_MAX || (u64)ts.nsec >= 1000000000) return -E_INVAL;
    *deadline = (absolute ? 0 : ticks) + ts.sec * HZ + (ts.nsec * HZ + 999999999) / 1000000000;
    if (absolute && realtime) *deadline-=MIN(*deadline,boot_time*HZ);
    return 0;
}
/* Keep deadlines in the clock's own time base. An absolute periodic timer
 * can start before boot and still has to fire on the original boundaries. */
static u64 timer_now(Object *o) {
    return ticks+(o->timer.clock==0?boot_time*HZ:0);
}
u64 timer_expirations(Object *o) {
    u64 now=timer_now(o),due=o->timer.deadline,period=o->timer.interval;
    if (!due || due>now) return 0;
    return 1+(period?(now-due)/period:0);
}
static struct Timespec timer_time(u64 value) {
    return (struct Timespec){value/HZ,value%HZ*(1000000000/HZ)};
}
static int timer_fd(int nr,int fd,unsigned flags,u64 ptr,u64 old) {
    if (nr==283) {
        if ((fd!=0 && fd!=1 && fd!=7) || (flags&~0x80800u)) return -E_INVAL;
        int next=install(TIMER_OBJ,0);
        if (next<0) return next;
        Object *o=object(next,TIMER_OBJ);
        o->timer.clock=fd;
        o->flags=2|(flags&2048);
        if (flags&0x80000) current->files->cloexec|=1ull<<next;
        return next;
    }
    Object *o=object(fd,TIMER_OBJ);
    if (!o) return (unsigned)fd>=MAX_FD || !current->files->slot[fd]?-E_BADF:-E_INVAL;
    u64 period=0,due=0;
    if (nr==286) {
        if (flags&~3u) return -E_INVAL;
        int rc=timeout(ptr,true,false,&period);
        if (!rc) rc=timeout(ptr+sizeof(struct Timespec),true,false,&due);
        if (rc) return rc;
        if (due && !(flags&1)) due+=timer_now(o);
    }
    if (old || nr==287) {
        u64 now=timer_now(o),next=o->timer.deadline+timer_expirations(o)*o->timer.interval;
        struct Timespec value[]={timer_time(o->timer.interval),timer_time(next>now?next-now:0)};
        if (!copyout(old,value,sizeof(value))) return -E_FAULT;
    }
    if (nr==286) {
        o->timer.interval=period;
        o->timer.deadline=due;
        poll_consumed(fd);
    }
    return 0;
}
/* FUTEX_WAKE_OP updates the second word and tests its previous signed value.
 * A syscall cannot be preempted on SF's single CPU. */
static int wake_op(u64 addr,int n,int n2,u64 addr2,u32 encoded) {
    unsigned op=encoded>>28,cmp=(encoded>>24)&15;
    int arg=(int)(encoded<<8)>>20,limit=(int)(encoded<<20)>>20;
    if ((addr2&3) || n<0 || n2<0) return -E_INVAL;
    if ((op&7)>4 || cmp>5) return -E_NOSYS;
    if (op&8) arg=1u<<(arg&31);
    int old;
    if (!copyin(&old,addr2,4)) return -E_FAULT;
    u32 value;
    switch (op&7) {
    case 0: value=arg; break;
    case 1: value=(u32)old+arg; break;
    case 2: value=old|arg; break;
    case 3: value=old&~arg; break;
    default: value=old^arg; break;
    }
    if (!copyout(addr2,&value,4)) return -E_FAULT;
    bool matches[]={old==limit,old!=limit,old<limit,old<=limit,old>limit,old>=limit};
    int count=futex_wake(addr,n);
    return count+(matches[cmp]?futex_wake(addr2,n2):0);
}
static int futex(u64 addr, int op, int val, u64 time,u64 addr2,u32 encoded) {
    if (addr & 3) return -E_INVAL;
    bool realtime=op&256;
    op &= 127;
    if (op==5) return wake_op(addr,val,time,addr2,encoded);
    if (op == 1 || op == 10) return futex_wake(addr, val);
    if (op != 0 && op != 9) return -E_NOSYS;
    int word;
    if (!copyin(&word, addr, 4)) return -E_FAULT;
    if (word != val) return -E_AGAIN;
    u64 deadline = 0;
    if (time) {
        int rc = timeout(time, op == 9, realtime, &deadline);
        if (rc) return rc;
        if (deadline <= ticks) return -E_TIMEDOUT;
    }
    current->state = FUTEX;
    current->wait_key = addr;
    current->wake_at = deadline;
    return 0;
}
static int duplicate(int src, int dst, int minimum) {
    Files *f = current->files;
    if (!object(src, FILE_OBJ) && !object(src,PIPE_OBJ) && !object(src,SOCK_OBJ) && !object(src,EPOLL_OBJ) &&
        !object(src,MEMFD_OBJ) && !object(src,COUNTER_OBJ) && !object(src,TIMER_OBJ) && !object(src,NOTIFY_OBJ)) return -E_BADF;
    if (dst == -1) {
        if (minimum < 0) return -E_INVAL;
        for (dst = minimum; dst < MAX_FD && f->slot[dst]; ++dst) {}
        if (dst >= MAX_FD) return -E_MFILE;
    }
    if ((unsigned)dst >= MAX_FD) return -E_BADF;
    if (dst == src) return dst;
    close_fd(dst);
    f->slot[dst] = f->slot[src];
    f->slot[src]->refs++;
    return dst;
}
static i64 dispatch(Syscall *f) {
    u64 a=f->rdi, b=f->rsi, c=f->rdx, d=f->r10, e=f->r8, g=f->r9;
    Vm *vm = current->vm;
    switch (f->rax) {
    case 7: case 23: case 232: case 233: case 270: case 271: case 281: case 291: case 213: return poll_call(f);
    case 41 ... 55: case 288: return socket_call(f);
    case 319: return memfd_create(a,b);
    case 253: case 254: case 255: case 294: return inotify_call(f->rax,a,b,c);
    case 283: case 286: return timer_fd(f->rax,a,b,c,d);
    case 287: return timer_fd(f->rax,a,0,0,b);
    case 284: case 290: {
        if (f->rax==284) b=0;
        if (b&~0x80801ull) return -E_INVAL;
        int fd=install(COUNTER_OBJ,b&1);
        if (fd<0) return fd;
        Object *o=object(fd,COUNTER_OBJ);
        o->pos=(u32)a; o->flags=2|(b&2048);
        if (b&0x80000) current->files->cloexec|=1ull<<fd;
        return fd;
    }
    case 0: return file_read(a,b,c,NULL);
    case 1: return file_write(a,b,c,NULL);
    case 2: return openat(-100,a,b,c);
    case 3: return close_fd(a);
    case 4: case 6: return stat_at(-100,a,b,f->rax==6?256:0);
    case 5: return stat_fd(a,b);
    case 8: return seek(a,b,c);
    case 9: return mmap(a,b,c,d,e,g);
    case 10:
        if (!policy_memory(permissions(c))) return -E_ACCES;
        if (c&2) for (unsigned i=0;i<COUNT(vm->regions);i++) {
            VmRegion *r=vm->regions+i;
            if (r->section && !(r->protection&2) && a<r->base+r->size && a+b>r->base) return -E_ACCES;
        }
        return !(a % PAGE) && vm_protect(vm,a,b,permissions(c)) ? 0 : -E_INVAL;
    case 11:
        if (a % PAGE || !b || b > MAP_LIMIT) return -E_INVAL;
        return unmap(a,b);
    case 12: return brk(a);
    case 13: return sigaction(a,b,c,d);
    case 14: return sigmask(a,b,c,d);
    case 16: {
        /* FIONBIO is generic: Rust and glibc set it on pipes as well as sockets. */
        if (b==SF_FIONBIO && (unsigned)a<MAX_FD && current->files->slot[(unsigned)a]) {
            Object *o=current->files->slot[(unsigned)a];
            int enabled;
            if (!copyin(&enabled,c,sizeof(enabled))) return -E_FAULT;
            o->flags=(o->flags&~2048u)|(enabled?2048:0);
            return 0;
        }
        Object *file=object(a,FILE_OBJ);
        if (file && file->node->kind==BLOCKDEV) return block_ioctl(file->node,b,c);
#ifndef __aarch64__
        if (file && file->node->kind==FRAMEBUFFER) return framebuffer_ioctl(b,c);
#endif
        Object *sock=object(a,SOCK_OBJ);
        if (!sock && ((unsigned)a>=MAX_FD || !current->files->slot[(unsigned)a])) return -E_BADF;
        i64 rc = sock?socket_ioctl(sock,b,c):tty_ioctl(a,b,c);
        if (strace_enabled && rc==-E_NOTTY) {
            logstr("[ioctl] notty pid="); number(current->pid); logstr(" fd="); number((int)a);
            logstr(" req="); hex(b); putc('\n');
        }
        return rc;
    }
    case 17: return file_read(a,b,c,&d);
    case 18: return file_write(a,b,c,&d);
    case 19: case 20: return vector_io(a,b,c,f->rax == 20);
    case 21: case 269: case 439: {
        char path[PATH_MAX];
        int rc = f->rax==21?path_at(-100,a,path):path_at(a,b,path);
        if (rc) return rc;
        Node *n=lookup(path,false);
        return !n?-E_NOENT:node_access(n,f->rax==21?b:c)?0:-E_ACCES;
    }
    case 22: case 293: return pipe_create(a,f->rax==22?0:b);
    case 24: yield(); return 0;
    case 25: return remap(a,b,c,d,e);
    case 26:
        if (a%PAGE || a>=USER_TOP || b>USER_TOP-a || (c&~7u) || (c&5)==5) return -E_INVAL;
        /* MS_ASYNC need not wait for writeback. read_regular() and other
         * views see the resident pages until a sync, unmap or exit. */
        if (c==1) return 0;
        return linux_sync_views(current,a,a+ROUND(b,PAGE),false);
    case 32: return duplicate(a,-1,0);
    case 33: return duplicate(a,b,0);
    case 292: {
        if (a==b || b>=MAX_FD || (c&~0x80000ull)) return -E_INVAL;
        int fd=duplicate(a,b,0);
        if (fd>=0 && c) current->files->cloexec|=1ull<<fd;
        return fd;
    }
    case 35: case 230: {
        u64 deadline;
        int rc = timeout(f->rax == 35 ? a : c, f->rax == 230 && (b & 1), a==0, &deadline);
        if (rc) return rc;
        if (deadline > ticks) { current->state = SLEEPING; current->wake_at = deadline; }
        return 0;
    }
    case 37: {
        u64 left=current->alarm>ticks?(current->alarm-ticks+HZ-1)/HZ:0;
        current->alarm=a?ticks+(u64)(u32)a*HZ:0;
        return left;
    }
    case 38: { /* ITIMER_REAL, one-shot */
        i64 it[4];
        if (a || !copyin(it,b,sizeof(it))) return a?-E_INVAL:-E_FAULT;
        if (it[0] || it[1] || (u64)it[2]>INT32_MAX || (u64)it[3]>=1000000) return -E_INVAL;
        u64 left=current->alarm>ticks?current->alarm-ticks:0;
        u64 old[]={0,0,left/HZ,(left%HZ)*(1000000/HZ)};
        if (c && !copyout(c,old,sizeof(old))) return -E_FAULT;
        u64 delay=it[2]*HZ+(it[3]*HZ+999999)/1000000;
        current->alarm=delay?ticks+delay:0;
        return 0;
    }
    case 39: return current->pid;
    case 40: {
        Object *in=object(b,FILE_OBJ);
        if (!in || !node_load(in->node)) return -E_INVAL;
        u64 off=in->pos;
        if (c && !copyin(&off,c,8)) return -E_FAULT;
        if (off>=in->node->size) return 0;
        size_t count=MIN(d,in->node->size-off);
        Object *out=object(a,FILE_OBJ);
        if (!out || !is_tty(out->node) || !(out->flags&3)) return -E_INVAL;
        i64 done=tty_write(out,(const char *)in->node->data+off,count);
        if (done<0 || current->state==IO_WAIT) return done;
        off+=done;
        if (!c) in->pos=off; else if (!copyout(c,&off,8)) return -E_FAULT;
        return done;
    }
    case 56: return task_clone(a,b,c,d,e);
    case 57: case 58: return task_clone(17,0,0,0,0);
    case 59: return execve(a,b,c);
    case 60: case 231: task_exit(a, f->rax == 231); return 0;
    case 61: return wait_child(a,b,c);
    case 62: case 200:
        if ((int)a<0) { signal_group(-(int)a,b); return 0; }
        return send_signal(a,b);
    case 63: {
        const char name[6][65] = {"Linux","sf","6.1.0-sf","SF kernel",ARCH_NAME,"local"};
        return copyout(a,name,sizeof(name)) ? 0 : -E_FAULT;
    }
    case 72: {
        Object *o = object(a, FILE_OBJ);
        if (!o) o=object(a,PIPE_OBJ);
        if (!o) o=object(a,SOCK_OBJ);
        if (!o) o=object(a,MEMFD_OBJ);
        if (!o) o=object(a,COUNTER_OBJ);
        if (!o) o=object(a,TIMER_OBJ);
        if (!o) o=object(a,EPOLL_OBJ);
        if (!o) o=object(a,NOTIFY_OBJ);
        if (!o) return -E_BADF;
        u64 bit = 1ull << (unsigned)a;
        if (b == 0 || b==1030) {
            int fd=duplicate(a,-1,c);
            if (fd>=0 && b==1030) current->files->cloexec|=1ull<<fd;
            return fd;
        }
        if (b == 1) return !!(current->files->cloexec & bit);
        if (b == 2) {
            if (c & 1) current->files->cloexec |= bit;
            else current->files->cloexec &= ~bit;
            return 0;
        }
        if (b == 3) return o->flags;
        if (b == 4) { o->flags=(o->flags&3)|(c&3072); return 0; }
        if (b>=5 && b<=7) return record_lock(o,b,c);
        if ((b==1033 || b==1034) && o->type==MEMFD_OBJ) return memfd_seals(o,b,c);
        return -E_INVAL;
    }
    case 73: return file_lock(a,b);
    case 74: case 75: case 162: case 306: {
        int rc=linux_sync_views(current,0,USER_TOP,false);
        return rc?rc:volume_sync(false);
    }
    case 277: { /* sync_file_range: lwext4 only supports whole-volume flushes. */
        Object *o=object(a,FILE_OBJ);
        if (!o) return object(a,PIPE_OBJ) || object(a,SOCK_OBJ)?-E_SPIPE:-E_BADF;
        if ((d&~7ull) || b>INT64_MAX || c>INT64_MAX-b) return -E_INVAL;
        if (!o->node->disk && o->node->kind!=TMPFILE && o->node->kind!=REGULAR) return -E_SPIPE;
        return d && o->node->disk?volume_sync(false):0;
    }
    case 76: case 77: case 90: case 91: case 92: case 93: case 94: case 132: case 235:
    case 260: case 268: case 280: {
        int nr=f->rax; Node *n;
        if (nr==77 && object(a,MEMFD_OBJ)) return memfd_resize(object(a,MEMFD_OBJ),b);
        bool at=nr>=260;
        if (nr==77 || nr==91 || nr==93 || (nr==280 && !b)) {
            Object *o=object(a,FILE_OBJ); if (!o) return -E_BADF;
            if (nr==77 && !(o->flags&3)) return -E_INVAL;
            n=o->node;
        } else {
            char path[PATH_MAX];
            int rc=path_flags(at?(int)a:-100,at?b:a,path,nr!=94 && !(nr==280 && d&256));
            if (rc) return rc;
            n=lookup(path,false); if (!n) return -E_NOENT;
        }
        if (nr<=77) return vfs_setattr(n,TRUNCATE,b,0);
        if (nr==90 || nr==91 || nr==268) return vfs_setattr(n,CHMOD,at?c:b,0);
        if (nr==132 || nr==235 || nr==280) {
            u64 ptr=at?c:b; struct Timespec t[2]={{boot_time+ticks/HZ,0},{boot_time+ticks/HZ,0}};
            if (ptr && nr==132) {
                if (!copyin(&t[0].sec,ptr,8) || !copyin(&t[1].sec,ptr+8,8)) return -E_FAULT;
            } else if (ptr && !copyin(t,ptr,sizeof(t))) return -E_FAULT;
            for (int i=0;i<2;i++) {
                if (t[i].nsec==1073741823) t[i].sec=boot_time+ticks/HZ;
                if (t[i].nsec==1073741822) t[i].sec=i?n->mtime:n->atime;
            }
            return vfs_setattr(n,TIMES,t[0].sec,t[1].sec);
        }
        u32 uid=at?c:b,gid=at?d:c;
        return vfs_setattr(n,CHOWN,uid==UINT32_MAX?n->uid:uid,gid==UINT32_MAX?n->gid:gid);
    }
    case 82: case 86: case 88: case 264: case 265: case 266: case 316: {
        bool link=f->rax==86 || f->rax==265, sym=f->rax==88 || f->rax==266,at=f->rax>=264;
        char src[PATH_MAX],dst[PATH_MAX];
        int rc=path_flags(at?(int)(sym?b:c):-100,at?(sym?c:d):b,dst,false);
        if (rc) return rc;
        if (sym) {
            if (!userstr(src,PATH_MAX,a)) return -E_FAULT;
            if (!*src) return -E_NOENT;
            return vfs_change(SYM,dst,src,0);
        }
        rc=path_flags(at?(int)a:-100,at?b:a,src,link && at && (e&1024));
        if (rc) return rc;
        if (f->rax==316) {
            if (e&~1ull) return -E_INVAL;
            if ((e&1) && lookup(dst,false)) return -E_EXIST;
        }
        return vfs_change(link?LINK:RENAME,src,dst,0);
    }
    case 83: case 84: case 87: case 258: case 263: {
        bool at=f->rax>=258,dir=f->rax==84 || (f->rax==263 && (c&512));
        char path[PATH_MAX]; int rc=path_flags(at?(int)a:-100,at?b:a,path,false);
        if (rc) return rc;
        if (f->rax==83 || f->rax==258) return vfs_change(MKDIR,path,NULL,(at?c:b)&~current->umask);
        Node *n=lookup(path,false);
        if (!n) return -E_NOENT;
        if (dir!=(n->kind==DIRECTORY)) return dir?-E_NOTDIR:-E_ISDIR;
        return vfs_change(dir?RMDIR:REMOVE_FILE,path,NULL,0);
    }
    case 85: return openat(-100,a,577,b);
    case 89: case 267: {
        bool at=f->rax==267; char path[PATH_MAX],out[PATH_MAX];
        int rc=path_flags(at?(int)a:-100,at?b:a,path,false);
        if (rc) return rc;
        int n=link_target(path,out); if (n<0) return n;
        n=MIN((u64)n,at?d:c);
        return copyout(at?c:b,out,n)?n:-E_FAULT;
    }
    case 95: { unsigned old=current->umask; current->umask=a&0777; return old; }
    case 96: {
        struct Timespec t={boot_time+ticks/HZ,(ticks%HZ)*(1000000/HZ)}; u64 zone=0;
        return (!a || copyout(a,&t,16)) && (!b || copyout(b,&zone,8))?0:-E_FAULT;
    }
    case 99: {
        struct {
            u64 uptime,loads[3],total,free,shared,buffers,swap,swap_free;
            u16 tasks,pad; u32 reserved; u64 high,high_free; u32 unit,tail;
        } info={.uptime=uptime_ticks()/HZ,.total=memory_pages()*PAGE,.free=free_pages()*PAGE,.unit=1};
        for (unsigned i=0;i<3;i++) info.loads[i]=(load_average[i]*65536ull+50)/100;
        for (unsigned i=0;i<MAX_TASK;i++) if (task_at(i)) info.tasks++;
        return copyout(a,&info,sizeof(info))?0:-E_FAULT;
    }
    case 102: case 104: case 105: case 106: case 107: case 108:
    case 115: case 116: case 117: case 118: case 119: case 120: case 125: case 126:
        return identity_call(f->rax,a,b,c);
    case 127: { /* rt_sigpending */
        u64 pending=current->pending & current->sigmask;
        if (b>sizeof(pending)) return -E_INVAL;
        return copyout(a,&pending,b)?0:-E_FAULT;
    }
    case 130: { /* rt_sigsuspend */
        u64 old=current->sigmask;
        if (!a) return -E_FAULT;
        int rc=sigmask(2,a,0,b);
        if (rc) return rc;
        current->wait_key=old;
        current->state=WAIT_SIGNAL;
        return -E_INTR;
    }
    case 137: {
        char path[PATH_MAX]; int rc=path_at(-100,a,path);
        return rc?rc:statfs(lookup(path,false),b);
    }
    case 138: {
        Object *o=object(a,FILE_OBJ);
        return o?statfs(o->node,b):-E_BADF;
    }
    case 157: /* prctl */
        if (a==1) { /* PR_SET_PDEATHSIG: a parent death delivers this signal */
            if (b>64) return -E_INVAL;
            return task_set_pdeath_sig(current->tid,(int)b);
        }
        if (a==2) { /* PR_GET_PDEATHSIG */
            int sig=task_pdeath_sig(current->tid);
            return copyout(b,&sig,sizeof(sig))?0:-E_FAULT;
        }
        if (a==15) { /* PR_SET_NAME */
            char name[16]={0};
            for (unsigned i=0;i<15;i++) {
                if (!copyin(name+i,b+i,1)) return -E_FAULT;
                if (!name[i]) break;
            }
            memcpy(current->comm,name,16); return 0;
        }
        if (a==16) return copyout(b,current->comm,16)?0:-E_FAULT;
        if (a==7) return current->cred.keep_caps;
        if (a==8 && b<=1) { current->cred.keep_caps=b; return 0; }
        if (a==23) return b<=40?!!(ID_CAPS&(1ull<<b)):-E_INVAL;
        if (a==27) return current->cred.keep_caps?16:0;
        if (a==38 && b==1 && !c && !d && !e) { current->cred.no_new_privs=true; return 0; }
        if (a==39 && !b && !c && !d && !e) return current->cred.no_new_privs;
        return -E_INVAL;
    /* xattrs are disabled on our mounts. Coreutils distinguishes an
     * unsupported filesystem from a kernel without these syscalls. */
    case 188: case 189: case 190: case 191: case 192: case 193:
    case 194: case 195: case 196: case 197: case 198: case 199: {
        unsigned variant=(f->rax-188)%3;
        if (variant==2) {
            if (!object(a,FILE_OBJ)) return -E_BADF;
        } else {
            char path[PATH_MAX]; int rc=path_flags(-100,a,path,variant==0);
            if (rc) return rc;
            if (!lookup(path,false)) return -E_NOENT;
        }
        return f->rax>=194 && f->rax<=196?0:-E_OPNOTSUPP;
    }
    case 201: { i64 sec=boot_time+ticks/HZ; return !a || copyout(a,&sec,8)?sec:-E_FAULT; }
    case 203: case 204: { /* sched_{set,get}affinity on the single online CPU */
        u64 mask=1;
        if (a && !task_find(a)) return -E_SRCH;
        if (!b) return -E_INVAL;
        if (f->rax==203) return !copyin(&mask,c,1)?-E_FAULT:(mask&1)?0:-E_INVAL;
        if (b&7) return -E_INVAL;
        return copyout(c,&mask,8)?8:-E_FAULT;
    }
    case 309: {
        u32 zero=0;
        return (!a || copyout(a,&zero,4)) && (!b || copyout(b,&zero,4))?0:-E_FAULT;
    }
    case 221: return object(a,FILE_OBJ)?0:-E_BADF;
    case 273:
        if (b!=24) return -E_INVAL;
        current->robust=a; return 0;
    case 274: {
        Task *t=a?task_find(a):current; if (!t) return -E_SRCH;
        u64 size=24;
        return copyout(b,&t->robust,8) && copyout(c,&size,8)?0:-E_FAULT;
    }
    case 332: return statx(a,b,c,e);
    case 334: return -E_NOSYS;
    case 79: {
        int len=strlen(current->cwd)+1;
        return b<(u64)len?-34:copyout(a,current->cwd,len)?len:-E_FAULT;
    }
    case 80: case 81: {
        char path[PATH_MAX]; Node *node;
        if (f->rax==81) {
            Object *o=object(a,FILE_OBJ); if (!o) return -E_BADF;
            node=o->node;
        } else {
            int rc=path_at(-100,a,path); if (rc) return rc;
            node=lookup(path,false);
        }
        if (!node || node->kind!=DIRECTORY) return node?-E_NOTDIR:-E_NOENT;
        strcopy(current->cwd,PATH_MAX,node->path); return 0;
    }
    case 109: case 121: case 124: {
        Task *t=a?task_find(a):current;
        if (!t || t->state==ZOMBIE) return -E_SRCH;
        if (f->rax==109) {
            int group=b?(int)b:t->pid;
            if (group<0) return -E_INVAL;
            if (t->pid!=current->pid && t->ppid!=current->pid) return -E_SRCH;
            if (t->sid!=current->sid || t->pid==t->sid) return -E_PERM;
            if (group!=t->pid) {
                unsigned i=0;
                for (;i<MAX_TASK;i++) {
                    Task *member=task_at(i);
                    if (member && member->sid==t->sid && member->pgid==group) break;
                }
                if (i==MAX_TASK) return -E_PERM;
            }
            t->pgid=group; return 0;
        }
        return f->rax==121?t->pgid:t->sid;
    }
    case 111: return current->pgid;
    case 112:
        if (current->pgid==current->pid) return -E_PERM;
        current->detached_console=true;
        return current->sid=current->pgid=current->pid;
    case 110: return current->ppid;
    case 158:
        if (a == 0x1002 && b < USER_TOP) { current->fs = b; return 0; }
        if (a == 0x1001 && b < USER_TOP) { current->gs = b; return 0; }
        if (a == 0x1003) return copyout(b,&current->fs,8) ? 0 : -E_FAULT;
        return -E_INVAL;
    case 186: return current->tid;
    case 165: case 166: {
        char path[PATH_MAX],type[32];
        int rc=path_at(-100,f->rax==165?b:a,path);
        if (rc) return rc;
        if (f->rax==166) return vfs_unmount(path);
        return userstr(type,sizeof(type),c)?vfs_mount(path,type):-E_FAULT;
    }
    case 318: return random_bytes(a,b);
    case 326: return file_copy(a,b,c,d,e,g);
    case 202: return futex(a,b,c,d,e,g);
    case 217: return getdents(a,b,c);
    case 218: current->clear_tid = a; return current->tid;
    case 228: {
        struct Timespec t = {ticks/HZ, (ticks%HZ) * (1000000000/HZ)};
        if (a==0 || a==5 || a==8) t.sec+=boot_time;
        return copyout(b,&t,sizeof(t)) ? 0 : -E_FAULT;
    }
    case 229: { /* clock_getres */
        if (a>9) return -E_INVAL;
        struct Timespec resolution={0,1000000000/HZ};
        return !b || copyout(b,&resolution,sizeof(resolution))?0:-E_FAULT;
    }
    case 234: return send_signal(b,c);
    case 257: return openat(a,b,c,d);
    case 262: {
        if (d & 0x1000) {
            char first;
            if (!b || (copyin(&first,b,1) && !first)) {
                return stat_fd(a,c);
            }
        }
        return stat_at(a,b,c,d);
    }
    case 302: {
        if ((a && a != (u64)current->pid) || c) return -E_PERM;
        u64 limit = b == 3 ? STACK_SIZE : b == 7 ? MAX_FD : UINT64_MAX;
        u64 limits[] = {limit,limit};
        return !d || copyout(d,limits,sizeof(limits)) ? 0 : -E_FAULT;
    }
    default: return -E_NOSYS;
    }
}
bool strace_enabled;
static unsigned missing[512];
void strace_summary(void) {
    if (!strace_enabled) return;
    for (;;) {
        unsigned top=0;
        for (unsigned i=1;i<COUNT(missing);i++) if (missing[i]>missing[top]) top=i;
        if (!missing[top]) break;
        logstr("[strace] ENOSYS nr="); number(top); logstr(" count="); number(missing[top]); putc('\n');
        missing[top]=0;
    }
}
void linux_call(Syscall *f) {
    if (f->rax == 15) {
        if (signal_return()) task_fault(11);
        return;
    }
    u64 nr=f->rax;
    f->rax = dispatch(f);
    switch (nr) {
    case 0: case 17: case 19: case 45: case 47: account_io(false,f->rax); poll_consumed(f->rdi); break;
    case 1: case 18: case 20: case 44: case 46: account_io(true,f->rax); poll_consumed(f->rdi); break;
    case 43: case 288: poll_consumed(f->rdi); break;
    }
    if (current->state!=IO_WAIT) current->io_deadline=0;
    if (strace_enabled && (i64)f->rax==-E_NOSYS) {
        if (nr<COUNT(missing)) missing[nr]++;
        logstr("[strace] pid="); number(current->pid); logstr(" nr="); number(nr); logstr(" ENOSYS\n");
    }
}
