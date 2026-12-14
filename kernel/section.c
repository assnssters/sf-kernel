#include "kernel.h"

/* All sections start at file offset zero. The largest one for an inode
 * covers every resident page, including pages held only by surviving views.
 * Names, lengths, file handles and access rights stay per section. */
static SharedSection *files;
static SharedSection *largest(Node *node) {
    SharedSection *best=NULL;
    for (SharedSection *s=files;s;s=s->next)
        if ((!best || s->size>best->size) && same_file(node,s->file->node)) best=s;
    return best;
}
bool section_busy(Node *node,u64 size) {
    SharedSection *s=node?largest(node):NULL;
    return s && size<s->size;
}
/* POSIX mappings retain an open description of an unlinked inode. Only
 * NT sections block deleting the name or replacing it with another file. */
bool section_delete_busy(Node *node) {
    if (node) for (SharedSection *s=files;s;s=s->next)
        if (!s->posix && same_file(node,s->file->node)) return true;
    return false;
}
SharedSection *section_create(Object *file,u64 size,u32 protection) {
    if (!size || size>SECTION_LIMIT) return NULL;
    unsigned count=ROUND(size,PAGE)/PAGE;
    SharedSection *s=kmalloc(sizeof(*s)+count*sizeof(u64));
    if (!s) return NULL;
    Node *node=file?file->node:NULL;
    SharedSection *prev=file?largest(node):NULL;
    unsigned i=0;
    for (;i<count;i++) {
        u64 offset=i*PAGE;
        if (prev && offset<prev->size) {
            if (!page_ref(prev->pages[i])) break;
            s->pages[i]=prev->pages[i];
        } else {
            s->pages[i]=page_alloc();
            if (!s->pages[i]) break;
            if (file) memcpy(phys(s->pages[i]),node->data+offset,MIN(PAGE,node->size-offset));
        }
    }
    if (i<count) {
        while (i) page_free(s->pages[--i]);
        kfree(s); return NULL;
    }
    s->size=size; s->protection=protection; s->file=file; s->posix=false;
    if (file) { file->refs++; s->next=files; files=s; }
    return s;
}
void section_release(SharedSection *s) {
    if (!s) return;
    if (s->file) {
        SharedSection **link=&files;
        while (*link!=s) link=&(*link)->next;
        *link=s->next;
        object_put(s->file);
    }
    for (unsigned i=0;i*PAGE<s->size;i++) page_free(s->pages[i]);
    kfree(s);
}

/* Ordinary I/O and mapped I/O may alternate within one page. Only update
 * the range that reached the file. Private copies have their own PTEs. */
void section_update(Node *node,u64 pos,const void *src,size_t n) {
    SharedSection *s=largest(node);
    while (s && n && pos<ROUND(s->size,PAGE)) {
        size_t len=MIN(n,PAGE-pos%PAGE);
        void *p=phys(s->pages[pos/PAGE]+pos%PAGE);
        if (!src) memset(p,0,len);
        else {
            if (p!=src) memcpy(p,src,len);
            src=(const u8 *)src+len;
        }
        pos+=len; n-=len;
    }
}
void read_regular(Node *node,u64 pos,void *dst,size_t n) {
    SharedSection *s=largest(node);
    while (s && n && pos<ROUND(s->size,PAGE)) {
        size_t len=MIN(n,PAGE-pos%PAGE);
        memcpy(dst,phys(s->pages[pos/PAGE]+pos%PAGE),len);
        pos+=len; dst=(u8 *)dst+len; n-=len;
    }
    if (n) memcpy(dst,node->data+pos,n);
}

/* Compare the shared backing against the file cache once. The first ext4
 * write invalidates that cache. A private page never enters s->pages. */
int section_flush(const Task *owner,SharedSection *s,u64 begin,u64 end) {
    if (!s->file) return 0;
    Node *node=s->file->node;
    end=MIN(end,s->size);
    if (end>node->size || !node_load(node)) return -E_IO;
    u64 dirty[SECTION_LIMIT/PAGE/64]={0};
    for (u64 pos=begin;pos<end;pos+=PAGE) {
        unsigned page=pos/PAGE;
        if (memcmp(node->data+pos,phys(s->pages[page]),MIN(PAGE,end-pos)))
            dirty[page/64]|=1ull<<(page%64);
    }
    for (u64 pos=begin;pos<end;pos+=PAGE) {
        unsigned page=pos/PAGE;
        if (!(dirty[page/64]&(1ull<<(page%64)))) continue;
        size_t len=MIN(PAGE,end-pos);
        i64 done=write_regular(owner,node,pos,phys(s->pages[page]),len);
        if (done!=(i64)len) return done<0?done:-E_IO;
    }
    return 0;
}
