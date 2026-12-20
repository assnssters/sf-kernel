#include "kernel.h"

/* Anonymous file pages belong to the open description. Each mapping and
 * queued SCM_RIGHTS transfer holds its own reference, independent of close. */
int memfd_create(u64 name,unsigned flags) {
    char label[250];
    if (!userstr(label,sizeof(label),name)) return -E_FAULT;
    if (flags&~3u) return -E_INVAL;
    int fd=install(MEMFD_OBJ,0);
    if (fd<0) return fd;
    Object *o=object(fd,MEMFD_OBJ);
    o->private=kmalloc(sizeof(Memfd));
    if (!o->private) { close_fd(fd); return -E_NOMEM; }
    ((Memfd *)o->private)->sealable=(flags&2)!=0;
    o->flags=2;
    if (flags&1) current->files->cloexec|=1ull<<fd;
    return fd;
}
/* Linux seal bits: SEAL=1 SHRINK=2 GROW=4 WRITE=8 FUTURE_WRITE=16. */
enum { F_SEAL_SEAL=1, F_SEAL_SHRINK=2, F_SEAL_GROW=4, F_SEAL_WRITE=8, F_SEAL_FUTURE_WRITE=16 };
int memfd_resize(Object *o,size_t size) {
    Memfd *file=o->private;
    if (size>32*1024*1024) return -E_FBIG;
    if ((file->seals&F_SEAL_SHRINK) && size<file->size) return -E_PERM;
    if ((file->seals&F_SEAL_GROW) && size>file->size) return -E_PERM;
    size_t old=ROUND(file->size,PAGE)/PAGE,count=ROUND(size,PAGE)/PAGE;
    if (count>old) {
        u64 *pages=kmalloc(count*sizeof(*pages));
        if (!pages) return -E_NOMEM;
        memcpy(pages,file->pages,old*sizeof(*pages));
        for (size_t i=old;i<count;i++) if (!(pages[i]=page_alloc())) {
            while (i>old) page_free(pages[--i]);
            kfree(pages); return -E_NOMEM;
        }
        kfree(file->pages); file->pages=pages;
    } else {
        for (size_t i=count;i<old;i++) page_free(file->pages[i]);
        if (size<file->size && size%PAGE) memset(phys(file->pages[count-1]+size%PAGE),0,PAGE-size%PAGE);
    }
    file->size=size;
    return 0;
}
i64 memfd_io(Object *o,u64 buf,size_t n,u64 *offset,bool write) {
    Memfd *file=o->private;
    u64 *pos=offset?offset:&o->pos;
    if (!n || (!write && *pos>=file->size)) return 0;
    if (!write) n=MIN(n,file->size-*pos);
    if (!vm_check(current->vm,buf,n,write?0:RW)) return -E_FAULT;
    if (write) {
        if (file->seals&(F_SEAL_WRITE|F_SEAL_FUTURE_WRITE)) return -E_PERM;
        if (n>SIZE_MAX-*pos) return -E_FBIG;
        if (*pos+n>file->size) { int rc=memfd_resize(o,*pos+n); if (rc) return rc; }
    }
    for (size_t i=0;i<n;) {
        size_t k=MIN(n-i,PAGE-*pos%PAGE);
        void *p=phys(file->pages[*pos/PAGE]+*pos%PAGE);
        if (write) memcpy(p,(void *)(buf+i),k); else memcpy((void *)(buf+i),p,k);
        *pos+=k; i+=k;
    }
    return n;
}
/* F_ADD_SEALS (1033) / F_GET_SEALS (1034). Seals are honoured for
 * F_SEAL_WRITE, F_SEAL_GROW and F_SEAL_SHRINK; the rest are recorded. */
i64 memfd_seals(Object *o,int cmd,u64 set) {
    Memfd *file=o->private;
    if (cmd==1034) return file->seals;
    if (!file->sealable) return -E_INVAL;
    if (set&~0x1ful) return -E_INVAL;
    if (file->seals&F_SEAL_SEAL) return -E_PERM; /* no new seals once sealed */
    if ((file->seals&set)==set) return 0;
    /* Existing mappings keep the pages they were given, so recording the
     * seal is enough to stop further writes through the fd. */
    file->seals|=set;
    return 0;
}
