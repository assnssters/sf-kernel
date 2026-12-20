#include "kernel.h"

/* Linux inotify records are indivisible, including the padded filename. */
typedef struct { int wd; u32 mask; char path[PATH_MAX]; } InWatch;
typedef struct Notify {
    struct Notify *next;
    unsigned used;
    int serial;
    InWatch watch[32];
    u8 queue[8192];
} Notify;
static Notify *instances;

static void queue(Notify *n,int wd,u32 mask,u32 cookie,const char *name) {
    size_t len=name && *name?ROUND(strlen(name)+1,16ull):0;
    struct { int wd; u32 mask,cookie,len; } event={wd,mask,cookie,len};
    size_t bytes=sizeof(event)+len;
    if (n->used+bytes>sizeof(n->queue)-sizeof(event)) {
        if (n->used+sizeof(event)>sizeof(n->queue)) return;
        event=(typeof(event)){-1,0x4000,0,0}; bytes=sizeof(event); len=0;
    }
    memcpy(n->queue+n->used,&event,sizeof(event));
    if (len) { memset(n->queue+n->used+sizeof(event),0,len); memcpy(n->queue+n->used+sizeof(event),name,strlen(name)); }
    n->used+=bytes;
}
void inotify_event(const char *path,u32 mask,bool dir) {
    for (Notify *n=instances;n;n=n->next) for (unsigned i=0;i<COUNT(n->watch);i++) {
        InWatch *w=n->watch+i;
        if (!w->wd) continue;
        size_t len=strlen(w->path);
        bool self=equal(path,w->path);
        const char *name=NULL;
        if (!self && starts(path,w->path) && (len==1 || path[len]=='/')) {
            name=path+len+(len!=1);
            for (const char *p=name;*p;p++) if (*p=='/') { name=NULL; break; }
        }
        if (!self && !name) continue;
        u32 bits=mask&w->mask;
        if (!bits) continue;
        queue(n,w->wd,bits|(dir?0x40000000:0),0,name);
        if (w->mask&0x80000000) { queue(n,w->wd,0x8000,0,NULL); w->wd=0; }
    }
}
void inotify_release(Object *o) {
    Notify *n=o->private,**p=&instances;
    while (*p && *p!=n) p=&(*p)->next;
    if (*p) *p=n->next;
    kfree(n);
}
unsigned inotify_events(Object *o) { return ((Notify *)o->private)->used?1:0; }
i64 inotify_read(Object *o,u64 dst,size_t size) {
    Notify *n=o->private;
    if (!n->used) return io_wait(o->flags);
    size_t bytes=0;
    while (bytes<n->used) {
        u32 len; memcpy(&len,n->queue+bytes+12,4);
        size_t next=16+len;
        if (next>size-bytes) break;
        bytes+=next;
    }
    if (!bytes) return -E_INVAL;
    if (!copyout(dst,n->queue,bytes)) return -E_FAULT;
    n->used-=bytes;
    for (unsigned i=0;i<n->used;i++) n->queue[i]=n->queue[bytes+i];
    return bytes;
}
int inotify_call(unsigned nr,u64 a,u64 b,u64 c) {
    if (nr==253 || nr==294) {
        unsigned flags=nr==253?0:a;
        if (flags&~0x80800u) return -E_INVAL;
        int fd=install(NOTIFY_OBJ,0); if (fd<0) return fd;
        Object *o=object(fd,NOTIFY_OBJ);
        Notify *n=kmalloc(sizeof(*n));
        if (!n) { close_fd(fd); return -E_NOMEM; }
        o->private=n; o->flags=flags&2048;
        n->next=instances; instances=n;
        if (flags&0x80000) current->files->cloexec|=1ull<<fd;
        return fd;
    }
    Object *o=object(a,NOTIFY_OBJ); if (!o) return -E_BADF;
    Notify *n=o->private;
    if (nr==255) {
        for (unsigned i=0;i<COUNT(n->watch);i++) if (n->watch[i].wd==(int)b) {
            queue(n,b,0x8000,0,NULL); n->watch[i].wd=0; return 0;
        }
        return -E_INVAL;
    }
    char src[PATH_MAX],path[PATH_MAX];
    if (!userstr(src,sizeof(src),b)) return -E_FAULT;
    int rc=resolve_path(current->cwd,src,path,!(c&0x2000000)); if (rc) return rc;
    Node *node=lookup(path,false); if (!node) return -E_NOENT;
    if ((c&0x1000000) && node->kind!=DIRECTORY) return -E_NOTDIR;
    if (!(c&0xfff)) return -E_INVAL;
    if (!node_access(node,4)) return -E_ACCES;
    InWatch *empty=NULL;
    for (unsigned i=0;i<COUNT(n->watch);i++) {
        InWatch *w=n->watch+i;
        if (!w->wd) empty=w;
        else if (equal(w->path,path)) {
            if (c&0x10000000) return -E_EXIST;
            w->mask=c&0x20000000?w->mask|c:c; return w->wd;
        }
    }
    if (!empty) return -28;
    empty->wd=++n->serial; empty->mask=c;
    strcopy(empty->path,sizeof(empty->path),path);
    return empty->wd;
}
