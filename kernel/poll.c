#include "kernel.h"

#ifdef __aarch64__
typedef struct { u32 events; u64 data; } Event;
#else
typedef struct PACKED { u32 events; u64 data; } Event;
#endif
typedef struct { int fd; u16 events,revents; } Pollfd;

static unsigned ready(int fd) {
    if ((unsigned)fd>=MAX_FD || !current->files->slot[fd]) return 32;
    Object *o=current->files->slot[fd];
    if (o->type==SOCK_OBJ) return socket_events(o);
    if (o->type==COUNTER_OBJ) return (o->pos?1:0)|(o->pos<UINT64_MAX-1?4:0);
    if (o->type==PIPE_OBJ) {
        Pipe *p=o->pipe;
        if (o->flags&1) return p->ends<2?8:p->used<sizeof(p->data)?4:0;
        return (p->used?1:0)|(p->ends<2?16:0);
    }
    if (o->type==FILE_OBJ && o->node->kind==CONSOLE) return 4|tty_ready(o->tty);
    return 5;
}
static bool wait_for(i64 ms) {
    if (!ms) return false;
    if (!current->io_deadline) current->io_deadline=ms<0?UINT64_MAX:ticks+(ms+9)/10;
    return ticks<current->io_deadline;
}
static int interval(u64 ptr,bool usec,i64 *ms) {
    i64 t[2]; *ms=-1;
    if (!ptr) return 0;
    if (!copyin(t,ptr,sizeof(t))) return -E_FAULT;
    i64 unit=usec?1000:1000000;
    if (t[0]<0 || t[0]>INT32_MAX || t[1]<0 || t[1]>=1000*unit) return -E_INVAL;
    *ms=t[0]*1000+(t[1]+unit-1)/unit; return 0;
}
i64 poll_call(Syscall *f) {
    int nr=f->rax,rc=0; u64 a=f->rdi,b=f->rsi,c=f->rdx,d=f->r10;
    i64 ms=(int)c;
    if (nr==213 || nr==291) {
        int fd=install(EPOLL_OBJ,0); if (fd<0) return fd;
        Object *o=object(fd,EPOLL_OBJ); o->private=kmalloc(sizeof(Event)*MAX_FD);
        if (!o->private) { close_fd(fd); return -E_NOMEM; }
        if (nr==291 && (a&0x80000)) current->files->cloexec|=1u<<fd;
        return fd;
    }
    if (nr==232 || nr==233 || nr==281) {
        Object *o=object(a,EPOLL_OBJ); if (!o) return -E_BADF;
        Event *list=o->private;
        if (nr==233) {
            if (c>=MAX_FD || !current->files->slot[c]) return -E_BADF;
            if (c==a || b<1 || b>3) return -E_INVAL;
            if (b==1 && list[c].events) return -E_EXIST;
            if (b!=1 && !list[c].events) return -E_NOENT;
            Event ev={0};
            if (b!=2 && !copyin(&ev,d,sizeof(ev))) return -E_FAULT;
            if (b!=2) ev.events|=24;
            list[c]=ev; return 0;
        }
        if ((int)c<=0) return -E_INVAL;
        ms=(int)d;
        for (int i=0;i<MAX_FD && (u64)rc<c;i++) if (list[i].events) {
            Event ev=list[i]; ev.events&=ready(i);
            if (ev.events && !copyout(b+rc++*sizeof(ev),&ev,sizeof(ev))) return -E_FAULT;
        }
    } else if (nr==23 || nr==270) {
        if (a>MAX_FD) return -E_INVAL;
        int err=interval(f->r8,nr==23,&ms); if (err) return err;
        u64 ptr[3]={b,c,d},bits[3]={0}; unsigned masks[3]={25,12,2};
        for (int j=0;j<3;j++) if (ptr[j]) {
            u64 want;
            if (!copyin(&want,ptr[j],8)) return -E_FAULT;
            for (unsigned i=0;i<a;i++) if (want&(1ull<<i)) {
                unsigned events=ready(i); if (events&32) return -E_BADF;
                if (events&masks[j]) { bits[j]|=1ull<<i; rc++; }
            }
        }
        if (!rc && wait_for(ms)) return io_wait(0);
        for (int i=0;i<3;i++) if (ptr[i] && !copyout(ptr[i],bits+i,8)) return -E_FAULT;
        return rc;
    } else {
        if (b>MAX_FD) return -E_INVAL;
        if (nr==271) { int err=interval(c,false,&ms); if (err) return err; }
        for (unsigned i=0;i<b;i++) {
            Pollfd p; u64 ptr=a+i*sizeof(p);
            if (!copyin(&p,ptr,sizeof(p))) return -E_FAULT;
            p.revents=p.fd<0?0:ready(p.fd)&(p.events|56);
            if (p.revents) rc++;
            if (!copyout(ptr,&p,sizeof(p))) return -E_FAULT;
        }
    }
    return !rc && wait_for(ms)?io_wait(0):rc;
}
