#include "win.h"

/* Each extent is a page-aligned allocation from the NT virtual memory
 * manager. Coalesce free runs in place, returning empty extents on compact. */
typedef struct Region Region;
typedef struct Heap {
    Region *regions;
    SIZE_T maximum,used;
    DWORD options,lock;
} Heap;
struct Region { Region *next; SIZE_T bytes; };
typedef struct { SIZE_T capacity,used; } Block;
#define EMPTY ((SIZE_T)-1)
static Heap process;
/* Wine headers inline GetProcessHeap as NtCurrentTeb()->Peb->ProcessHeap. */
BOOL WINAPI SfKernelAttach(HINSTANCE module,DWORD reason,LPVOID reserved) {
    (void)module; (void)reserved;
    if (reason==DLL_PROCESS_ATTACH) {
        char *peb;
        __asm__("movq %%gs:0x60,%0":"=r"(peb));
        *(Heap **)(peb+0x30)=&process;
    }
    return TRUE;
}
static void acquire(Heap *heap) {
    while (__atomic_exchange_n(&heap->lock,1,__ATOMIC_ACQUIRE)) Sleep(1);
}
static void release(Heap *heap) { __atomic_store_n(&heap->lock,0,__ATOMIC_RELEASE); }
static Block *next(Block *b) { return (Block *)((BYTE *)(b+1)+b->capacity); }
static Block *end(Region *r) { return (Block *)((BYTE *)r+r->bytes); }
static void merge(Block *b,Block *limit) {
    while (next(b)<limit && next(b)->used==EMPTY) b->capacity+=sizeof(Block)+next(b)->capacity;
}
static void split(Block *b,SIZE_T size) {
    SIZE_T n=(size+15)&~(SIZE_T)15;
    if (n+sizeof(Block)+16<=b->capacity) {
        SIZE_T left=b->capacity-n-sizeof(Block);
        b->capacity=n;
        *next(b)=(Block){left,EMPTY};
    }
    b->used=size;
}
static Region *grow(Heap *heap,SIZE_T size) {
    SIZE_T bytes=(size+sizeof(Region)+sizeof(Block)+65535)&~(SIZE_T)65535;
    Region *r=VirtualAlloc(NULL,bytes,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!r) return NULL;
    *r=(Region){heap->regions,bytes}; heap->regions=r;
    *(Block *)(r+1)=(Block){bytes-sizeof(*r)-sizeof(Block),EMPTY};
    return r;
}
EXPORT HANDLE WINAPI GetProcessHeap(void) { return &process; }
EXPORT HANDLE WINAPI HeapCreate(DWORD options,SIZE_T initial,SIZE_T maximum) {
    if (initial>64*1024*1024 || (maximum && maximum<initial) || (options&~HEAP_NO_SERIALIZE)) return NULL;
    Heap *h=VirtualAlloc(NULL,sizeof(*h),MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!h) return NULL;
    h->maximum=maximum; h->options=options;
    if (initial && !grow(h,initial)) { VirtualFree(h,0,MEM_RELEASE); return NULL; }
    return h;
}
EXPORT BOOL WINAPI HeapDestroy(HANDLE handle) {
    Heap *h=handle;
    if (!h || h==&process) return FALSE;
    while (h->regions) {
        Region *r=h->regions; h->regions=r->next; VirtualFree(r,0,MEM_RELEASE);
    }
    return VirtualFree(h,0,MEM_RELEASE);
}
static Block *allocate(Heap *h,SIZE_T size) {
    if (size>64*1024*1024 || (h->maximum && size>h->maximum-h->used)) return NULL;
    for (Region *r=h->regions;;r=r->next) {
        if (!r && !(r=grow(h,size))) return NULL;
        for (Block *b=(Block *)(r+1);b<end(r);b=next(b)) if (b->used==EMPTY) {
            merge(b,end(r));
            if (b->capacity>=size) { split(b,size); h->used+=size; return b; }
        }
    }
}
EXPORT PVOID WINAPI HeapAlloc(HANDLE handle,DWORD flags,SIZE_T size) {
    Heap *h=handle;
    if (!h) return NULL;
    acquire(h);
    Block *b=allocate(h,size?size:1);
    release(h);
    if (!b) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL; }
    if (flags&HEAP_ZERO_MEMORY) for (SIZE_T i=0;i<size;i++) ((BYTE *)(b+1))[i]=0;
    return b+1;
}
static Region *owner(Heap *h,const void *ptr) {
    for (Region *r=h->regions;r;r=r->next) {
        if ((ULONG_PTR)ptr<(ULONG_PTR)(r+1)+sizeof(Block) || (ULONG_PTR)ptr>=(ULONG_PTR)end(r)) continue;
        for (Block *b=(Block *)(r+1);b<end(r);b=next(b)) if (b+1==ptr && b->used!=EMPTY) return r;
        break;
    }
    return NULL;
}
EXPORT BOOL WINAPI HeapFree(HANDLE handle,DWORD flags,LPVOID ptr) {
    (void)flags;
    Heap *h=handle;
    if (!h || !ptr) return !!h;
    acquire(h);
    Region *r=owner(h,ptr);
    if (r) {
        Block *b=(Block *)ptr-1;
        h->used-=b->used; b->used=EMPTY; merge(b,end(r));
    }
    release(h); return r!=NULL;
}
EXPORT SIZE_T WINAPI HeapSize(HANDLE handle,DWORD flags,LPCVOID ptr) {
    (void)flags;
    Heap *h=handle;
    if (!h || !ptr) return EMPTY;
    acquire(h);
    SIZE_T n=owner(h,ptr)?((const Block *)ptr)[-1].used:EMPTY;
    release(h); return n;
}
EXPORT BOOL WINAPI HeapValidate(HANDLE handle,DWORD flags,LPCVOID ptr) {
    if (ptr) return HeapSize(handle,flags,ptr)!=EMPTY;
    Heap *h=handle;
    if (!h) return FALSE;
    acquire(h);
    SIZE_T total=0;
    for (Region *r=h->regions;r;r=r->next) for (Block *b=(Block *)(r+1);b<end(r);b=next(b)) {
        if (!b->capacity || b->capacity%16 || next(b)>end(r) || (b->used!=EMPTY && b->used>b->capacity)) {
            release(h); return FALSE;
        }
        if (b->used!=EMPTY) total+=b->used;
    }
    BOOL ok=total==h->used; release(h); return ok;
}
EXPORT LPVOID WINAPI HeapReAlloc(HANDLE handle,DWORD flags,LPVOID ptr,SIZE_T n) {
    Heap *h=handle;
    if (!h || !ptr) return NULL;
    if (!n) n=1;
    acquire(h);
    Region *r=owner(h,ptr);
    if (!r) { release(h); return NULL; }
    Block *b=(Block *)ptr-1;
    SIZE_T old=b->used;
    if (h->maximum && n>h->maximum-h->used+old) { release(h); return NULL; }
    merge(b,end(r));
    if (b->capacity>=n) { split(b,n); h->used+=n-old; }
    else {
        if (flags&HEAP_REALLOC_IN_PLACE_ONLY) { release(h); return NULL; }
        h->used-=old;
        Block *fresh=allocate(h,n);
        if (!fresh) { h->used+=old; release(h); return NULL; }
        for (SIZE_T i=0;i<old;i++) ((BYTE *)(fresh+1))[i]=((BYTE *)ptr)[i];
        b->used=EMPTY; ptr=fresh+1;
    }
    release(h);
    if (flags&HEAP_ZERO_MEMORY) for (SIZE_T i=old;i<n;i++) ((BYTE *)ptr)[i]=0;
    return ptr;
}
EXPORT SIZE_T WINAPI HeapCompact(HANDLE handle,DWORD flags) {
    (void)flags;
    Heap *h=handle;
    if (!h) return 0;
    acquire(h); SIZE_T largest=0;
    for (Region **link=&h->regions;*link;) {
        Region *r=*link;
        Block *first=(Block *)(r+1);
        for (Block *b=first;b<end(r);b=next(b)) if (b->used==EMPTY) {
            merge(b,end(r));
            if (b->capacity>largest) largest=b->capacity;
        }
        if (first->used==EMPTY && next(first)==end(r)) {
            *link=r->next; VirtualFree(r,0,MEM_RELEASE);
        } else link=&r->next;
    }
    release(h); return largest;
}
EXPORT HLOCAL WINAPI LocalFree(HLOCAL ptr) { return HeapFree(&process,0,ptr)?NULL:ptr; }
EXPORT HGLOBAL WINAPI GlobalAlloc(UINT flags,SIZE_T n) {
    return HeapAlloc(&process,(flags&GMEM_ZEROINIT)?HEAP_ZERO_MEMORY:0,n);
}
EXPORT HGLOBAL WINAPI GlobalFree(HGLOBAL h) { return HeapFree(&process,0,h)?NULL:h; }
EXPORT SIZE_T WINAPI GlobalSize(HGLOBAL h) {
    SIZE_T size=HeapSize(&process,0,h); return size==EMPTY?0:size;
}
EXPORT LPVOID WINAPI GlobalLock(HGLOBAL h) { return GlobalSize(h)?h:NULL; }
EXPORT BOOL WINAPI GlobalUnlock(HGLOBAL h) { SetLastError(GlobalSize(h)?0:ERROR_INVALID_HANDLE); return FALSE; }
EXPORT HLOCAL WINAPI LocalAlloc(UINT flags,SIZE_T n) {
    if (flags&LMEM_MOVEABLE) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    return HeapAlloc(&process,flags&LMEM_ZEROINIT?HEAP_ZERO_MEMORY:0,n);
}
