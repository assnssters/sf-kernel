#include "kernel.h"

#ifdef __aarch64__
typedef struct { u32 events; u64 data; } Event;
#else
typedef struct PACKED { u32 events; u64 data; } Event;
#endif
typedef struct { int fd; u16 events,revents; } Pollfd;
enum { ONESHOT=1u<<30, EDGE=1u<<31 };
typedef struct Watch {
    Object *target;
    struct Watch *next;
    Event event;
    unsigned delivered;
    int fd;
} Watch;
typedef struct { Watch items[MAX_FD]; unsigned start; } Epoll;

/* A watch belongs to an open file description. Closing a duplicate must
 * neither detach it nor transfer it to the next occupant of that number. */
static void unlink_watch(Watch *w) {
    Watch **link=&w->target->watches;
    while (*link!=w) link=&(*link)->next;
    *link=w->next;
    *w=(Watch){0};
}
void poll_release(Object *o) {
    while (o->watches) unlink_watch(o->watches);
    if (o->type!=EPOLL_OBJ || !o->private) return;
    Epoll *ep=o->private;
    for (int i=0;i<MAX_FD;i++) if (ep->items[i].target) unlink_watch(ep->items+i);
}

static unsigned events(Object *o,unsigned depth) {
    if (o->type==EPOLL_OBJ) {
        if (depth>=5) return 0;
        Epoll *ep=o->private;
        for (int i=0;i<MAX_FD;i++) {
            Watch *w=ep->items+i;
            if (w->target && (events(w->target,depth+1)&w->event.events&~w->delivered)) return 1;
        }
        return 0;
    }
    if (o->type==SOCK_OBJ) return socket_events(o);
    if (o->type==NOTIFY_OBJ) return inotify_events(o);
    if (o->type==TIMER_OBJ) return timer_expirations(o)?1:0;
    if (o->type==COUNTER_OBJ) return (o->pos?1:0)|(o->pos<UINT64_MAX-1?4:0);
    if (o->type==PIPE_OBJ) {
        Pipe *p=o->pipe;
        if (o->flags&1) return p->ends<2?8:p->used<sizeof(p->data)?4:0;
        return (p->used?1:0)|(p->ends<2?16:0);
    }
    if (o->type==FILE_OBJ && is_tty(o->node)) return tty_events(o);
    return 5;
}
static unsigned ready(int fd) {
    if ((unsigned)fd>=MAX_FD || !current->files->slot[fd]) return 32;
    return events(current->files->slot[fd],0);
}
void poll_consumed(int fd) {
    if ((unsigned)fd>=MAX_FD) return;
    Object *o=current->files->slot[fd];
    if (!o || !o->watches) return;
    unsigned now=events(o,0);
    for (Watch *w=o->watches;w;w=w->next) w->delivered&=now;
}
static int control(Object *o,int op,int fd,u64 ptr) {
    if ((unsigned)fd>=MAX_FD || !current->files->slot[fd]) return -E_BADF;
    Object *target=current->files->slot[fd];
    if (o==target || op<1 || op>3) return -E_INVAL;
    /* Linux polls pipes, sockets, ttys and character devices; only regular
     * files and directories are rejected with EPERM. */
    if (target->type==MEMFD_OBJ || (target->type==FILE_OBJ && target->node &&
        (target->node->kind==REGULAR || target->node->kind==DIRECTORY))) return -E_PERM;
    Epoll *ep=o->private;
    Watch *slot=NULL,*found=NULL;
    for (int i=0;i<MAX_FD;i++) {
        Watch *w=ep->items+i;
        if (w->target==target && w->fd==fd) found=w;
        if (!w->target && !slot) slot=w;
    }
    if (op==1 && found) return -E_EXIST;
    if (op!=1 && !found) return -E_NOENT;
    if (op==2) { unlink_watch(found); return 0; }
    Event ev;
    if (!copyin(&ev,ptr,sizeof(ev))) return -E_FAULT;
    if (!found) {
        if (!slot) return -E_NOMEM;
        found=slot;
        *found=(Watch){.target=target,.fd=fd,.next=target->watches};
        target->watches=found;
    }
    ev.events|=24;
    found->event=ev;
    found->delivered=0;
    return 0;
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
        Object *o=object(fd,EPOLL_OBJ); o->private=kmalloc(sizeof(Epoll));
        if (!o->private) { close_fd(fd); return -E_NOMEM; }
        if (nr==291 && (a&0x80000)) current->files->cloexec|=1ull<<fd;
        return fd;
    }
    if (nr==232 || nr==233 || nr==281) {
        Object *o=object(a,EPOLL_OBJ); if (!o) return -E_BADF;
        Epoll *ep=o->private;
        if (nr==233) return control(o,b,c,d);
        if ((int)c<=0) return -E_INVAL;
        ms=(int)d;
        unsigned start=ep->start;
        for (int i=0;i<MAX_FD && (u64)rc<c;i++) {
            unsigned index=(start+i)%MAX_FD;
            Watch *w=ep->items+index;
            if (!w->target || !w->event.events) continue;
            Event ev=w->event;
            ev.events&=events(w->target,0);
            w->delivered&=ev.events;
            ev.events&=~w->delivered;
            if (!ev.events) continue;
            if (!copyout(b+rc*sizeof(ev),&ev,sizeof(ev))) return -E_FAULT;
            rc++;
            ep->start=(index+1)%MAX_FD;
            if (w->event.events&EDGE) w->delivered|=ev.events;
            if (w->event.events&ONESHOT) w->event.events=0;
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
