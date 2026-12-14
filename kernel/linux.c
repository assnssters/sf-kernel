#include "kernel.h"

/* x86-64 Linux syscall register order: rdi, rsi, rdx, r10, r8, r9. */
struct Timespec { i64 sec, nsec; };
struct Stat {
    u64 dev, ino, nlink;
    u32 mode, uid, gid, pad;
    u64 rdev, size, blksize, blocks;
    struct Timespec times[3];
    u64 unused[3];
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
        if (n->disk) rc=volume_change(CHMOD,path,NULL,mode&~current->umask,0);
        else n->mode=0100000|(mode&0777&~current->umask);
        if (rc) { close_fd(fd); return rc; }
    }
    return fd;
}
static int stat_node(Node *node, u64 dst) {
    if (!node) return -E_NOENT;
    struct Stat st = {.dev=1, .ino=(u64)node / sizeof(Node), .nlink=1, .mode=node->mode,
                      .size=node->size, .blksize=4096, .blocks=(node->size + 511)/512};
    if (node->disk) { st.dev=2; st.ino=node->ino; st.nlink=node->links; }
    st.uid=node->uid; st.gid=node->gid;
    st.times[0].sec=node->atime; st.times[1].sec=st.times[2].sec=node->mtime;
    return copyout(dst, &st, sizeof(st)) ? 0 : -E_FAULT;
}
static int stat_at(int fd, u64 src, u64 dst,int flags) {
    char path[PATH_MAX];
    int rc = path_flags(fd,src,path,!(flags&256));
    return rc ? rc : stat_node(lookup(path, false), dst);
}
static int statx(int fd,u64 name,unsigned flags,u64 ptr) {
    char path[PATH_MAX],first;
    Node *n;
    if ((flags&4096) && (!name || (copyin(&first,name,1) && !first))) {
        Object *o=object(fd,FILE_OBJ); if (!o) return -E_BADF;
        n=o->node;
    } else {
        int rc=path_flags(fd,name,path,!(flags&256)); if (rc) return rc;
        n=lookup(path,false); if (!n) return -E_NOENT;
    }
    struct {
        u32 mask,blksize; u64 attr; u32 links,uid,gid; u16 mode,pad;
        u64 ino,size,blocks,supported; struct Timespec atime,btime,ctime,mtime;
        u32 rmajor,rminor,major,minor; u64 reserved[14];
    } st={.mask=0x7ff,.blksize=4096,.links=n->disk?n->links:1,.mode=n->mode,.uid=n->uid,.gid=n->gid,
          .ino=n->disk?n->ino:(u64)n/sizeof(*n),.size=n->size,.blocks=(n->size+511)/512,.minor=n->disk?2:1,
          .atime={n->atime,0},.ctime={n->mtime,0},.mtime={n->mtime,0}};
    return copyout(ptr,&st,sizeof(st))?0:-E_FAULT;
}
static i64 seek(int fd, i64 offset, int whence) {
    Object *o = object(fd, FILE_OBJ);
    if (!o) return -E_BADF;
    u64 base = whence == 1 ? o->pos : whence == 2 ? o->node->size : 0;
    if ((unsigned)whence > 2 || (offset < 0 && 0ull - offset > base) || (i64)(base + offset) < 0) return -E_INVAL;
    return o->pos = base + offset;
}
static i64 vector_io(int fd, u64 vec, int n, bool write) {
    if ((unsigned)n > 1024) return -E_INVAL;
    i64 total = 0;
    for (int i = 0; i < n; ++i) {
        struct { u64 base, len; } v;
        if (!copyin(&v, vec+i*sizeof(v), sizeof(v))) return total ? total : -E_FAULT;
        i64 rc = write ? file_write(fd, v.base, v.len, NULL) : file_read(fd, v.base, v.len, NULL);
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
        /* The final on-disk entry switches the cursor to the VFS overlay. */
        const u64 overlay=1ull<<62;
        u64 off=dir->pos;
        if (dir->node->disk && off<overlay) {
            unsigned ino,type;
            int rc=volume_item(dir->node->path,&off,d.name,&ino,&type);
            if (rc<0) return rc;
            if (rc) { d.ino=ino; d.type=type; d.offset=off==UINT64_MAX?overlay:off; }
            else off=overlay;
        }
        if (!d.name[0]) {
            Node *n = vfs_child(dir->node, dir->node->disk?off-overlay:off);
            if (!n) break;
            const char *name = n->path + strlen(dir->node->path);
            if (*name == '/') ++name;
            strcopy(d.name, sizeof(d.name), name);
            d.ino = (u64)n / sizeof(Node); d.offset = off+1;
            d.type = (n->mode >> 12) & 15;
        }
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
static i64 mmap(u64 addr, u64 len, int prot, int flags, int fd, u64 off) {
    if (!len || len > 64*1024*1024 || off % PAGE || !(flags & 2)) return -E_INVAL;
    Vm *vm = current->vm;
    bool fixed = flags & 0x100010;
    if (fixed && (!addr || addr % PAGE)) return -E_INVAL;
    if (!fixed) addr = vm->next;
    Object *o = NULL;
    if (!(flags & 32)) {
        o = object(fd, FILE_OBJ);
        if (!o || !node_load(o->node)) return -E_BADF;
    }
    if (flags & 16) vm_unmap(vm, addr, len);
    if (!vm_map(vm, addr, len, o ? NX : permissions(prot))) return -E_NOMEM;
    if (o && off < o->node->size) vm_put(vm, addr, o->node->data+off, MIN(len, o->node->size-off));
    if (o) vm_protect(vm,addr,len,permissions(prot));
    if (!fixed) vm->next += ROUND(len, PAGE);
    return addr;
}
static u64 brk(u64 end) {
    Vm *vm = current->vm;
    if (end < vm->brk_base || end - vm->brk_base > 64*1024*1024) return vm->brk;
    u64 from = ROUND(vm->brk, PAGE), to = ROUND(end, PAGE);
    if (to > from && !vm_map(vm, from, to - from, RW | NX)) return vm->brk;
    if (to < from) vm_unmap(vm, to, from - to);
    return vm->brk = end;
}
static i64 remap(u64 old,u64 size,u64 len,unsigned flags,u64 dest) {
    Vm *vm=current->vm;
    if (!size || !len || size>64*1024*1024 || len>64*1024*1024 || old%PAGE || (flags&~3u)) return -E_INVAL;
    size=ROUND(size,PAGE); len=ROUND(len,PAGE);
    u64 prot;
    if (!vm_flags(vm,old,&prot) || !vm_check(vm,old,size,0)) return -E_FAULT;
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
        vm_unmap(vm,dest,len);
    }
    if (!vm_map(vm,dest,len,prot)) return -E_NOMEM;
    if (!vm_put(vm,dest,(void *)old,MIN(len,size))) { vm_unmap(vm,dest,len); return -E_FAULT; }
    if (!(flags&2)) vm->next+=len;
    vm_unmap(vm,old,size); return dest;
}
static int strings(u64 vec, char out[][ARG_SIZE]) {
    if (!vec) return 0;
    for (int i = 0; i <= MAX_ARGS; ++i) {
        u64 ptr;
        if (!copyin(&ptr, vec+i*8, 8)) return -1;
        if (!ptr) return i;
        if (i == MAX_ARGS || !userstr(out[i], ARG_SIZE, ptr)) return -1;
    }
    return -1;
}
static int execve(u64 path, u64 argv, u64 envp) {
    char name[PATH_MAX];
    int rc = path_at(-100, path, name);
    if (rc) return rc;
    Args args = {0};
    args.argc = strings(argv, args.argv);
    args.envc = strings(envp, args.env);
    if (args.argc < 0 || args.envc < 0) return -E_FAULT;
    return exec_image(name, &args);
}
static int sigaction(unsigned sig, u64 act, u64 old, size_t size) {
    if (sig == 0 || sig > 64 || sig == 9 || sig == 19 || size != 8) return -E_INVAL;
    Action *a = &current->actions[sig-1], new;
    if (act && !copyin(&new, act, sizeof(new))) return -E_FAULT;
    if (old && !copyout(old, a, sizeof(*a))) return -E_FAULT;
    if (act) *a = new;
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
static int timeout(u64 src, bool absolute, u64 *deadline) {
    struct Timespec ts;
    if (!copyin(&ts, src, sizeof(ts))) return -E_FAULT;
    if (ts.sec < 0 || ts.sec > INT32_MAX || (u64)ts.nsec >= 1000000000) return -E_INVAL;
    *deadline = (absolute ? 0 : ticks) + ts.sec * HZ + (ts.nsec * HZ + 999999999) / 1000000000;
    return 0;
}
static int futex(u64 addr, int op, int val, u64 time) {
    if (addr & 3) return -E_INVAL;
    op &= 127;
    if (op == 1 || op == 10) return futex_wake(addr, val);
    if (op != 0 && op != 9) return -E_NOSYS;
    int word;
    if (!copyin(&word, addr, 4)) return -E_FAULT;
    if (word != val) return -E_AGAIN;
    u64 deadline = 0;
    if (time) {
        int rc = timeout(time, op == 9, &deadline);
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
    int limit=current->nofile[0];
    if (!object(src, FILE_OBJ) && !object(src,PIPE_OBJ) && !object(src,SOCK_OBJ) && !object(src,EPOLL_OBJ)) return -E_BADF;
    if (dst == -1) {
        if (minimum < 0) return -E_INVAL;
        for (dst = minimum; dst < limit && f->slot[dst]; ++dst) {}
        if (dst >= limit) return -E_MFILE;
    }
    if (dst<0 || dst>=limit) return -E_BADF;
    if (dst == src) return dst;
    close_fd(dst);
    f->slot[dst] = f->slot[src];
    f->slot[src]->refs++;
    return dst;
}
static int statfs(Node *node,u64 dst) {
    if (!node) return -E_NOENT;
    FsStats stats={.bsize=PAGE,.frsize=PAGE,.namelen=PATH_MAX-1,.fsid=1,.type=0x01021994};
    if (node->disk) {
        int rc=volume_stats(&stats);
        if (rc) return rc;
    } else if (equal(node->path,"/proc") || starts(node->path,"/proc/")) stats.type=0x9fa0;
    else if (equal(node->path,"/sys") || starts(node->path,"/sys/")) stats.type=0x62656572;
    else stats.blocks=stats.bfree=stats.bavail=free_pages();
    return copyout(dst,&stats,sizeof(stats))?0:-E_FAULT;
}
static int limits(int pid,unsigned resource,u64 set,u64 get) {
    Task *t=pid?task_find(pid):current;
    if (!t) return -E_SRCH;
    if (resource>=16) return -E_INVAL;
    u64 limit=resource==3?STACK_SIZE:UINT64_MAX;
    u64 fixed[2]={limit,limit},next[2];
    u64 *old=resource==7?t->nofile:fixed;
    if (set) {
        if (!copyin(next,set,sizeof(next))) return -E_FAULT;
        if (next[0]>next[1]) return -E_INVAL;
        if (next[1]>old[1] || (resource!=7 && memcmp(next,old,sizeof(next)))) return -E_PERM;
    }
    if (get && !copyout(get,old,sizeof(next))) return -E_FAULT;
    if (set) memcpy(old,next,sizeof(next));
    return 0;
}
/* ITIMER_REAL and alarm share one timer on the thread group leader. */
struct Timeval { i64 sec,usec; };
static struct Timeval remaining(u64 duration) {
    return (struct Timeval){duration/HZ,duration%HZ*(1000000/HZ)};
}
static i64 real_timer(int nr,unsigned which,u64 arg,u64 old) {
    Task *t=task_find(current->pid);
    if (!t) return -E_SRCH;
    u64 left=t->alarm_at>ticks?t->alarm_at-ticks:0;
    if (nr==37) {
        t->alarm_at=which?ticks+(u64)which*HZ:0;
        t->alarm_period=0;
        return left/HZ+((left && left<HZ) || left%HZ>=HZ/2);
    }
    if (which!=0) return -E_INVAL;
    struct Timeval prev[]={remaining(t->alarm_period),remaining(left)},value[2]={0};
    if (nr==36) return copyout(arg,prev,sizeof(prev))?0:-E_FAULT;
    if (arg && !copyin(value,arg,sizeof(value))) return -E_FAULT;
    u64 duration[2];
    for (int i=0;i<2;i++) {
        if ((u64)value[i].sec>UINT32_MAX || (u64)value[i].usec>=1000000) return -E_INVAL;
        duration[i]=value[i].sec*HZ+(value[i].usec*HZ+999999)/1000000;
    }
    if (old && !copyout(old,prev,sizeof(prev))) return -E_FAULT;
    t->alarm_at=duration[1]?ticks+duration[1]:0;
    t->alarm_period=duration[1]?duration[0]:0;
    return 0;
}
static i64 dispatch(Frame *f) {
    u64 a=f->rdi, b=f->rsi, c=f->rdx, d=f->r10, e=f->r8, g=f->r9;
    Vm *vm = current->vm;
    switch (f->rax) {
    case 7: case 23: case 232: case 233: case 270: case 271: case 281: case 291: case 213: return poll_call(f);
    case 41 ... 55: case 288: return socket_call(f);
    case 0: return file_read(a,b,c,NULL);
    case 1: return file_write(a,b,c,NULL);
    case 2: return openat(-100,a,b,c);
    case 3: return close_fd(a);
    case 4: case 6: return stat_at(-100,a,b,f->rax==6?256:0);
    case 5: {
        Object *o = object(a,FILE_OBJ);
        return o ? stat_node(o->node,b) : -E_BADF;
    }
    case 8: return seek(a,b,c);
    case 9: return mmap(a,b,c,d,e,g);
    case 10: return !(a % PAGE) && vm_protect(vm,a,b,permissions(c)) ? 0 : -E_INVAL;
    case 11:
        if (a % PAGE || !b || b > 64*1024*1024) return -E_INVAL;
        vm_unmap(vm,a,b); return 0;
    case 12: return brk(a);
    case 13: return sigaction(a,b,c,d);
    case 14: return sigmask(a,b,c,d);
    case 16: return tty_ioctl(a,b,c);
    case 17: return file_read(a,b,c,&d);
    case 18: return file_write(a,b,c,&d);
    case 19: case 20: return vector_io(a,b,c,f->rax == 20);
    case 21: case 269: case 439: {
        char path[PATH_MAX];
        int rc = f->rax==21?path_at(-100,a,path):path_at(a,b,path);
        return rc ? rc : lookup(path,false) ? 0 : -E_NOENT;
    }
    case 22: case 293: return pipe_create(a,f->rax==22?0:b);
    case 24: yield(); return 0;
    case 25: return remap(a,b,c,d,e);
    case 32: return duplicate(a,-1,0);
    case 33: return duplicate(a,b,0);
    case 292: {
        if (a==b || b>=MAX_FD || (c&~0x80000ull)) return -E_INVAL;
        int fd=duplicate(a,b,0);
        if (fd>=0 && c) current->files->cloexec|=1u<<fd;
        return fd;
    }
    case 35: case 230: {
        u64 deadline;
        int rc = timeout(f->rax == 35 ? a : c, f->rax == 230 && (b & 1), &deadline);
        if (rc) return rc;
        if (deadline > ticks) { current->state = SLEEPING; current->wake_at = deadline; }
        return 0;
    }
    case 36: case 37: case 38: return real_timer(f->rax,a,b,c);
    case 39: return current->pid;
    case 40: {
        Object *in=object(b,FILE_OBJ);
        if (!in || !node_load(in->node)) return -E_INVAL;
        u64 off=in->pos;
        if (c && !copyin(&off,c,8)) return -E_FAULT;
        if (off>=in->node->size) return 0;
        size_t count=MIN(d,in->node->size-off);
        Object *out=object(a,FILE_OBJ);
        if (!out || out->node->kind!=CONSOLE || !(out->flags&3)) return -E_INVAL;
        for (size_t i=0;i<count;i++) tty_putc(in->node->data[off+i]);
        off+=count;
        if (!c) in->pos=off; else if (!copyout(c,&off,8)) return -E_FAULT;
        return count;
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
        const char name[6][65] = {"Linux","sf","6.1.0-sf","SF kernel","x86_64","local"};
        return copyout(a,name,sizeof(name)) ? 0 : -E_FAULT;
    }
    case 72: {
        Object *o = object(a, FILE_OBJ);
        if (!o) o=object(a,PIPE_OBJ);
        if (!o) o=object(a,SOCK_OBJ);
        if (!o) return -E_BADF;
        u32 bit = 1u << (unsigned)a;
        if (b == 0 || b==1030) {
            int fd=duplicate(a,-1,c);
            if (fd>=0 && b==1030) current->files->cloexec|=1u<<fd;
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
        return -E_INVAL;
    }
    case 73: return file_lock(a,b);
    case 74: case 75: case 306:
        if (!object(a,FILE_OBJ)) return -E_BADF;
        return volume_sync(false);
    case 162: return volume_sync(false);
    case 137: {
        char path[PATH_MAX]; int rc=path_at(-100,a,path);
        return rc?rc:statfs(lookup(path,false),b);
    }
    case 138: {
        Object *o=object(a,FILE_OBJ);
        return o?statfs(o->node,b):-E_BADF;
    }
    case 76: case 77: case 90: case 91: case 92: case 93: case 94: case 132: case 235:
    case 260: case 268: case 280: {
        int nr=f->rax; char path[PATH_MAX];
        bool at=nr>=260;
        if (nr==77 || nr==91 || nr==93 || (nr==280 && !b)) {
            Object *o=object(a,FILE_OBJ); if (!o) return -E_BADF;
            strcopy(path,PATH_MAX,o->node->path);
        } else {
            int rc=path_flags(at?(int)a:-100,at?b:a,path,nr!=94 && !(nr==280 && d&256));
            if (rc) return rc;
        }
        Node *n=lookup(path,false); if (!n) return -E_NOENT;
        if (nr<=77) {
            if (n->kind==TMPFILE) {
                if (b>65536) return -E_FBIG;
                if (b>n->size) memset((void *)(n->data+n->size),0,b-n->size);
                n->size=b; return 0;
            }
            return volume_change(TRUNCATE,path,NULL,b,0);
        }
        if (nr==90 || nr==91 || nr==268) return vfs_change(CHMOD,path,NULL,at?c:b,0);
        if (nr==132 || nr==235 || nr==280) {
            u64 ptr=at?c:b; struct Timespec t[2]={{ticks/HZ,0},{ticks/HZ,0}};
            if (ptr && nr==132) {
                if (!copyin(&t[0].sec,ptr,8) || !copyin(&t[1].sec,ptr+8,8)) return -E_FAULT;
            } else if (ptr && !copyin(t,ptr,sizeof(t))) return -E_FAULT;
            for (int i=0;i<2;i++) {
                if (t[i].nsec==1073741823) t[i].sec=ticks/HZ;
                if (t[i].nsec==1073741822) t[i].sec=i?n->mtime:n->atime;
            }
            return vfs_change(TIMES,path,NULL,t[0].sec,t[1].sec);
        }
        u32 uid=at?c:b,gid=at?d:c;
        return vfs_change(CHOWN,path,NULL,uid==UINT32_MAX?n->uid:uid,gid==UINT32_MAX?n->gid:gid);
    }
    case 82: case 86: case 88: case 264: case 265: case 266: case 316: {
        bool link=f->rax==86 || f->rax==265, sym=f->rax==88 || f->rax==266,at=f->rax>=264;
        char src[PATH_MAX],dst[PATH_MAX];
        int rc=path_flags(at?(int)(sym?b:c):-100,at?(sym?c:d):b,dst,false);
        if (rc) return rc;
        if (sym) {
            if (!userstr(src,PATH_MAX,a)) return -E_FAULT;
            return vfs_change(SYM,dst,src,0,0);
        }
        rc=path_flags(at?(int)a:-100,at?b:a,src,link && at && (e&1024));
        if (rc) return rc;
        return vfs_change(link?LINK:RENAME,src,dst,0,0);
    }
    case 83: case 84: case 87: case 258: case 263: {
        bool at=f->rax>=258,dir=f->rax==84 || (f->rax==263 && (c&512));
        char path[PATH_MAX]; int rc=path_flags(at?(int)a:-100,at?b:a,path,false);
        if (rc) return rc;
        if (f->rax==83 || f->rax==258) return vfs_change(MKDIR,path,NULL,(at?c:b)&~current->umask,0);
        Node *n=lookup(path,false);
        if (!n) return -E_NOENT;
        if (dir!=(n->kind==DIRECTORY)) return dir?-E_NOTDIR:-E_ISDIR;
        if (n->kind==UNIX_NODE) { socket_unlink(n); return 0; }
        return vfs_change(dir?RMDIR:REMOVE_FILE,path,NULL,0,0);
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
        struct Timespec t={ticks/HZ,(ticks%HZ)*(1000000/HZ)}; u64 zone=0;
        return (!a || copyout(a,&t,16)) && (!b || copyout(b,&zone,8))?0:-E_FAULT;
    }
    case 118: case 120: {
        u32 id=0;
        return copyout(a,&id,4) && copyout(b,&id,4) && copyout(c,&id,4)?0:-E_FAULT;
    }
    case 201: { i64 sec=ticks/HZ; return !a || copyout(a,&sec,8)?sec:-E_FAULT; }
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
        if (f->rax==109) { t->pgid=b?(int)b:t->pid; return 0; }
        return f->rax==121?t->pgid:t->sid;
    }
    case 111: return current->pgid;
    case 112: return current->sid=current->pgid=current->pid;
    case 102: case 104: case 107: case 108: return 0;
    case 110: return current->ppid;
    case 157:
        if (a==15) {
            char name[16]={0};
            for (unsigned i=0;i<sizeof(name)-1;i++) {
                if (!copyin(name+i,b+i,1)) return -E_FAULT;
                if (!name[i]) break;
            }
            memcpy(current->comm,name,sizeof(name)); return 0;
        }
        if (a==16) return copyout(b,current->comm,16)?0:-E_FAULT;
        if (a==39) return 0; /* PR_GET_NO_NEW_PRIVS: exec never changes credentials. */
        return -E_INVAL;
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
    case 318: return (c&~7ull) || (c&6)==6 ? -E_INVAL : random_bytes(a,b);
    case 202: return futex(a,b,c,d);
    case 217: return getdents(a,b,c);
    case 218: current->clear_tid = a; return current->tid;
    case 228: {
        struct Timespec t = {ticks/HZ, (ticks%HZ) * (1000000000/HZ)};
        return copyout(b,&t,sizeof(t)) ? 0 : -E_FAULT;
    }
    case 234: return send_signal(b,c);
    case 257: return openat(a,b,c,d);
    case 262: {
        if (d & 0x1000) {
            char first;
            if (!b || (copyin(&first,b,1) && !first)) {
                Object *o = object(a,FILE_OBJ);
                return o ? stat_node(o->node,c) : -E_BADF;
            }
        }
        return stat_at(a,b,c,d);
    }
    case 97: return limits(0,a,0,b);
    case 160: return limits(0,a,b,0);
    case 302: return limits(a,b,c,d);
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
void linux_call(Frame *f) {
    if (f->rax == 15) {
        if (signal_return()) task_fault(11);
        return;
    }
    u64 nr=f->rax;
    f->rax = dispatch(f);
    if (current->state!=IO_WAIT) current->io_deadline=0;
    if (strace_enabled && (i64)f->rax==-E_NOSYS) {
        if (nr<COUNT(missing)) missing[nr]++;
        logstr("[strace] pid="); number(current->pid); logstr(" nr="); number(nr); logstr(" ENOSYS\n");
    }
}
