#include "kernel.h"

#define VALID 1
#ifdef __aarch64__
#include "mmu.h"
#define MAX_PAGES (0x50000000ull / PAGE)
#define USER (1ull<<55)
#define TABLE (USER|3)
#define ADDR 0x0000fffffffff000ull
static u64 leaf(u64 page,u64 flags) {
    return page | USER | ARM_PAGE | (flags&SHARED?1ull<<56:0) | (flags&NOACCESS?0:1) | (flags&RW?0:ARM_RO) | (flags&NX?ARM_UXN:0);
}
static u64 access_flags(u64 entry) {
    return (entry&VALID?0:NOACCESS) | (entry&ARM_RO?0:RW) | (entry&ARM_UXN?NX:0) | (entry&(1ull<<56)?SHARED:0);
}
#else
#define MAX_PAGES (3ull * 1024 * 1024 * 1024 / PAGE)
#define ADDR 0x000ffffffffff000ull
#define USER 4
#define TABLE (VALID|USER|RW)
static u64 leaf(u64 page,u64 flags) { return page|USER|flags|(flags&NOACCESS?0:VALID); }
static u64 access_flags(u64 entry) { return entry&(RW|NX|NOACCESS|WRITE_COPY|SHARED); }
#endif
static u64 available[MAX_PAGES / 64];
#ifdef __aarch64__
static u8 references[MAX_PAGES];
#else
static u8 *references;
#endif
static size_t pages, cursor,total_pages;
size_t memory_pages(void) { return total_pages; }
static Spinlock pmm;
static u64 active_root;
extern u64 boot_pml4[];

static bool is_free(size_t n) { return available[n / 64] & (1ull << (n % 64)); }
static void mark(size_t n, bool free) {
    u64 bit = 1ull << (n % 64);
    if (free) { available[n / 64] |= bit; pages++; }
    else { available[n / 64] &= ~bit; pages--; }
}
void memory_init(void) {
#ifdef __aarch64__
    extern char __end[];
    cursor=(u64)__end/PAGE;
    for (u64 n=cursor;n<MAX_PAGES;n++) mark(n,true);
    logstr("[mm] virt free pages="); number(pages); putc('\n');
#else
    struct PACKED Entry { u64 start, length; u32 type; };
    const struct Entry *map = phys(0x5004);
    for (u32 i = 0; i < *(u32 *)phys(0x5000); ++i) {
        if (map[i].type != 1) continue;
        u64 end = MIN(MAX_PAGES, (map[i].start + map[i].length) / PAGE);
        for (u64 n = ROUND(map[i].start, PAGE) / PAGE; n < end; ++n)
            if (n >= USER_MIN / PAGE && !is_free(n)) mark(n, true);
    }
    /* The supervisor's identity mapping is only 2 MiB. Keep page reference
     * counts in the direct map, sized to the highest usable E820 page. */
    size_t top=MAX_PAGES;
    while (top && !is_free(top-1)) top--;
    size_t count=ROUND(top,PAGE)/PAGE;
    for (size_t n=USER_MIN/PAGE,run=0;n<top;n++) {
        run=is_free(n)?run+1:0;
        if (run!=count) continue;
        size_t first=n+1-count;
        references=phys(first*PAGE);
        memset(references,0,top);
        for (size_t i=first;i<=n;i++) mark(i,false);
        break;
    }
    CHECK(references);
    logstr("[mm] E820 free pages="); number(pages); putc('\n');
#endif
    CHECK(pages > 1024);
    total_pages=pages;
}
size_t free_pages(void) { return pages; }
struct Range { u64 start,end,flags; char *out,*limit; };
static void emit_range(struct Range *r) {
    if (!r->end || r->out+96>=r->limit) return;
    char *p=digits(r->out,r->start,16,8); *p++='-';
    p=digits(p,r->end,16,8); *p++=' ';
    *p++=r->flags&NOACCESS?'-':'r'; *p++=r->flags&RW?'w':'-'; *p++=r->flags&NX?'-':'x';
    const char tail[]="p 00000000 00:00 0\n";
    memcpy(p,tail,sizeof(tail)-1); r->out=p+sizeof(tail)-1;
}
static void list_ranges(struct Range *r,u64 page,unsigned level,u64 va) {
    const u64 *pt=phys(page);
    for (unsigned i=0;i<(level==4?256:512);i++) {
        if (!(pt[i]&USER)) continue;
        u64 start=va+((u64)i<<(12+9*(level-1)));
        if (level>1) { list_ranges(r,pt[i]&ADDR,level-1,start); continue; }
        u64 flags=access_flags(pt[i]);
        if (start!=r->end || flags!=r->flags) { emit_range(r); r->start=start; r->flags=flags; }
        r->end=start+PAGE;
    }
}
size_t memory_info(char *buf,size_t size,Vm *vm) {
    if (vm) {
        struct Range r={.out=buf,.limit=buf+size};
        list_ranges(&r,vm->root,4,0); emit_range(&r);
        return r.out-buf;
    }
    return kformat(buf,size,"MemTotal: %12zu kB\nMemFree: %13zu kB\nMemAvailable: %8zu kB\n"
                   "Buffers: 0 kB\nCached: 0 kB\nSwapCached: 0 kB\nSwapTotal: 0 kB\nSwapFree: 0 kB\n"
                   "Dirty: 0 kB\nWriteback: 0 kB\nHugePages_Total: 0\nHugePages_Free: 0\n",
                   total_pages*4,pages*4,pages*4);
}
static u64 allocate(size_t count) {
    lock(&pmm);
    if (!count || count > pages) { unlock(&pmm); return 0; }
    for (size_t n = cursor, run = 0; n < MAX_PAGES; ++n) {
        run = is_free(n) ? run + 1 : 0;
        if (run != count) continue;
        size_t start = n + 1 - count;
        for (size_t i = start; i <= n; ++i) { mark(i, false); references[i]=1; }
        if (count == 1) cursor = n + 1;
        unlock(&pmm);
        memset(phys(start * PAGE), 0, count * PAGE);
        return start * PAGE;
    }
    unlock(&pmm);
    return 0;
}
u64 page_alloc(void) { return allocate(1); }
void page_free(u64 addr) {
    size_t n = addr / PAGE;
    lock(&pmm);
    CHECK(n >= USER_MIN / PAGE && n < MAX_PAGES && !is_free(n) && references[n]);
    if (!--references[n]) mark(n, true);
    if (cursor > n) cursor = n;
    unlock(&pmm);
}
bool page_ref(u64 addr) {
    size_t n=addr/PAGE;
    lock(&pmm);
    bool ok=n>=USER_MIN/PAGE && n<MAX_PAGES && !is_free(n) && references[n] && references[n]!=UINT8_MAX;
    if (ok) references[n]++;
    unlock(&pmm);
    return ok;
}

/* Small allocations share a page. Keep larger extents whole so a long-lived
 * object (e.g. a recurring lwIP timer) cannot pin a freed multi-page block. */
typedef struct Block {
    struct Block *next, *prev;
    size_t bytes;
    u32 extent;
    bool used;
} Block;
_Static_assert(sizeof(Block)%16==0,"heap payload alignment");
static Block *blocks;
static Spinlock heap;
void *kmalloc(size_t size) {
    if (size == 0 || size > MAX_PAGES * PAGE) return NULL;
    size = ROUND(size, 16ull);
    lock(&heap);
    Block *b = blocks;
    while (b && (b->used || b->bytes < size)) b = b->next;
    if (!b) {
        size_t count = ROUND(size + sizeof(*b), PAGE) / PAGE;
        u64 addr = allocate(count);
        if (!addr) { unlock(&heap); return NULL; }
        b = phys(addr);
        *b = (Block){.next=blocks,.bytes=count*PAGE-sizeof(*b),.extent=count};
        if (blocks) blocks->prev=b;
        blocks = b;
    }
    if (b->extent <= 1 && b->bytes >= size + sizeof(*b) + 16) {
        Block *tail = (void *)((u8 *)(b + 1) + size);
        *tail = (Block){.next=b->next,.prev=b,.bytes=b->bytes-size-sizeof(*b)};
        if (tail->next) tail->next->prev=tail;
        b->next = tail;
        b->bytes = size;
    }
    b->used = true;
    unlock(&heap);
    return memset(b + 1, 0, size);
}
void kfree(void *ptr) {
    if (!ptr) return;
    lock(&heap);
    Block *b = (Block *)ptr - 1;
    CHECK(b->used);
    b->used = false;
    /* Only the freed block's neighbors can become mergeable. Extent heads
     * prevent coalescing separate page allocations. */
    if (!b->extent && b->prev && !b->prev->used) b=b->prev;
    while (b->next && !b->next->used && !b->next->extent) {
        b->bytes+=sizeof(*b)+b->next->bytes;
        b->next=b->next->next;
        if (b->next) b->next->prev=b;
    }
    if (b->extent && b->bytes+sizeof(*b)==(size_t)b->extent*PAGE) {
        if (b->prev) b->prev->next=b->next;
        else blocks=b->next;
        if (b->next) b->next->prev=b->prev;
        size_t count=b->extent;
        for (size_t i=0;i<count;i++) page_free((u64)b-DIRECT+i*PAGE);
    }
    unlock(&heap);
}

void vm_switch(Vm *vm) {
    active_root = vm ? vm->root : (u64)boot_pml4;
#ifdef __aarch64__
    __asm__ volatile("dsb ishst; msr ttbr0_el1,%0; isb; tlbi vmalle1; dsb ish; isb" :: "r"(active_root) : "memory");
#else
    __asm__ volatile("mov %0,%%cr3" :: "r"(active_root) : "memory");
#endif
}
static void invalidate(Vm *vm, u64 va) {
#ifdef __aarch64__
    if (active_root==vm->root) __asm__ volatile("dsb ishst; tlbi vaae1,%0; dsb ish; isb" :: "r"(va>>12) : "memory");
#else
    if (active_root == vm->root) __asm__ volatile("invlpg (%0)" :: "r"(va) : "memory");
#endif
}
/* Drop empty branches bottom-up. A nonzero leaf also covers PROT_NONE. */
static void prune(u64 **links, unsigned depth) {
    while (depth) {
        u64 *entry = links[--depth];
        u64 addr = *entry & ADDR;
        u64 *table = phys(addr);
        for (unsigned i = 0; i < 512; ++i) if (table[i]) return;
        *entry = 0;
        page_free(addr);
    }
}
static u64 *walk(Vm *vm, u64 va, bool create, u64 **links) {
    if (va >= USER_TOP || va < USER_MIN) return NULL;
    u64 *table = phys(vm->root);
    unsigned depth = 0;
    for (int s = 39; s >= 21; s -= 9) {
        u64 *ent = &table[(va >> s) & 511];
        if (!(*ent & VALID)) {
            if (!create) return NULL;
            u64 page = page_alloc();
            if (!page) { prune(links,depth); return NULL; }
            *ent = page | TABLE;
        } else if (!(*ent&USER)) return NULL;
        links[depth++] = ent;
        table = phys(*ent & ADDR);
    }
    return &table[(va >> 12) & 511];
}
static u64 *pte(Vm *vm, u64 va) {
    u64 *links[3];
    return walk(vm,va,false,links);
}
Vm *vm_create(void) {
    Vm *vm = kmalloc(sizeof(*vm));
    if (!vm) return NULL;
    u64 root = page_alloc(), pdpt = page_alloc(), dir = page_alloc();
    if (!root || !pdpt || !dir) {
        if (root) page_free(root);
        if (pdpt) page_free(pdpt);
        if (dir) page_free(dir);
        kfree(vm);
        return NULL;
    }
    vm->root = root;
    vm->created = uptime_ticks();
    vm->refs = 1;
    vm->next = 0x2000000000ull;
    vm->thread_top = STACK_TOP - 2 * STACK_SIZE;
    *(u64 *)phys(root) = pdpt | TABLE;
    *(u64 *)phys(pdpt) = dir | TABLE;
#ifdef __aarch64__
    arm_kernel_blocks(phys(pdpt),phys(dir));
#else
    ((u64 *)phys(root))[256] = boot_pml4[256];
    *(u64 *)phys(dir) = 0x83; /* low 2 MiB, supervisor only */
#endif
    return vm;
}
static void free_table(u64 page, int level) {
    u64 *table = phys(page);
    for (int i = 0; i < (level == 4 ? 256 : 512); ++i) {
        if (!(table[i] & USER)) continue;
        u64 addr = table[i] & ADDR;
        if (level == 1) page_free(addr);
        else free_table(addr, level - 1);
    }
    page_free(page);
}
void vm_release(Vm *vm) {
    if (!vm || --vm->refs) return;
    if (active_root == vm->root) vm_switch(NULL);
    free_table(vm->root, 4);
    for (unsigned i=0;i<COUNT(vm->regions);i++) object_put(vm->regions[i].section);
    kfree(vm->loader);
    kfree(vm);
}
static bool range(u64 va, size_t n) {
    return va >= USER_MIN && va < USER_TOP && n <= USER_TOP - va;
}
/* All SF mappings are eagerly backed. Count user PTEs, excluding shared
 * sections and memfd views from the private commit charge. */
static void private_page(Vm *vm) {
    if (++vm->private_pages>vm->peak_private) vm->peak_private=vm->private_pages;
}
static void mapped_page(Vm *vm,u64 flags) {
    if (++vm->mapped>vm->peak_mapped) vm->peak_mapped=vm->mapped;
    if (!(flags&SHARED)) private_page(vm);
}
#ifndef __aarch64__
/* A section owns its backing pages. Only the writing PTE becomes private.
 * Handle user stores and kernel output buffers through the same transition. */
bool vm_write_copy(Vm *vm,u64 va) {
    u64 *entry=pte(vm,va);
    const u64 required=VALID|USER|WRITE_COPY|SHARED;
    if (!entry || (*entry&required)!=required) return false;
    u64 page=page_alloc(),old=*entry&ADDR;
    if (!page) return false;
    memcpy(phys(page),phys(old),PAGE);
    *entry=leaf(page,RW|(*entry&NX));
    invalidate(vm,va);
    private_page(vm);
    page_free(old);
    return true;
}
/* Walk across holes one absent page-table branch at a time. A non-present
 * PAGE_NOACCESS leaf still occupies its address. */
u64 vm_free_end(Vm *vm,u64 va) {
    while (va>=USER_MIN && va<USER_TOP) {
        const u64 *table=phys(vm->root);
        for (int shift=39;shift>=12;shift-=9) {
            u64 entry=table[(va>>shift)&511];
            if (!entry) { va=ROUND(va+1,1ull<<shift); break; }
            if (shift==12 || !(entry&USER)) return va;
            table=phys(entry&ADDR);
        }
    }
    return va;
}
#endif
void vm_unmap(Vm *vm, u64 va, size_t n) {
    if (!n || !range(va, n)) return;
    u64 end = ROUND(va+n,PAGE);
    for (u64 a = FLOOR(va); a < end;) {
        /* One walk and one emptiness check per 2 MiB leaf table. */
        u64 limit = MIN(end, ROUND(a+1,512*PAGE));
        u64 *links[3], *ent = walk(vm,a,false,links);
        if (!ent) { a = limit; continue; }
        for (; a < limit; a += PAGE, ++ent) {
            if (!(*ent & USER)) continue;
            u64 page = *ent & ADDR;
            vm->mapped--;
            if (!(access_flags(*ent)&SHARED)) vm->private_pages--;
            *ent = 0;
            invalidate(vm,a);
            page_free(page);
        }
        prune(links,COUNT(links));
    }
}
bool vm_map(Vm *vm, u64 va, size_t n, u64 flags) {
    if (!n || !range(va, n)) return false;
    for (u64 a = FLOOR(va); a < va + n; a += PAGE) {
        u64 *links[3], *ent = walk(vm,a,true,links);
        u64 page = ent && !*ent ? page_alloc() : 0;
        if (!page) {
            if (ent && !*ent) prune(links,COUNT(links));
            vm_unmap(vm, FLOOR(va), a - FLOOR(va));
            return false;
        }
        *ent = leaf(page,flags);
        mapped_page(vm,flags);
        invalidate(vm, a);
    }
    return true;
}
bool vm_map_pages(Vm *vm,u64 va,const u64 *pages,size_t count,u64 flags) {
    if (va%PAGE || !count || count>SIZE_MAX/PAGE || !range(va,count*PAGE)) return false;
    for (size_t i=0;i<count;i++) {
        u64 *links[3],*ent=walk(vm,va+i*PAGE,true,links);
        if (!ent || *ent || !page_ref(pages[i])) {
            if (ent && !*ent) prune(links,COUNT(links));
            vm_unmap(vm,va,i*PAGE);
            return false;
        }
        *ent=leaf(pages[i],flags);
        mapped_page(vm,flags);
        invalidate(vm,va+i*PAGE);
    }
    return true;
}
bool vm_check(Vm *vm, u64 va, size_t n, u64 flags) {
    if (!n) return true;
    if (!range(va, n)) return false;
    for (u64 a = FLOOR(va); a < va + n; a += PAGE) {
        u64 *ent = pte(vm, a);
        if (!ent || !(*ent & VALID)) return false;
        u64 prot=access_flags(*ent);
        if (flags & REQUIRE_EXEC && (prot & NX)) return false;
        if (flags & RW && !(prot & RW)) {
#ifndef __aarch64__
            if (prot&WRITE_COPY && vm_write_copy(vm,a)) continue;
#endif
            return false;
        }
    }
    return true;
}
bool vm_flags(Vm *vm, u64 va, u64 *flags) {
    u64 *ent = pte(vm, va);
    if (!ent || !(*ent & USER)) return false;
    *flags = access_flags(*ent);
    return true;
}
bool vm_protect(Vm *vm, u64 va, size_t n, u64 flags) {
    if (!n || !range(va,n)) return false;
    for (u64 a = FLOOR(va); a < va + n; a += PAGE) {
        u64 *ent = pte(vm, a);
        if (!ent || !(*ent & USER)) return false;
    }
    for (u64 a = FLOOR(va); a < va + n; a += PAGE) {
        u64 *ent = pte(vm, a);
        u64 prot=flags|(access_flags(*ent)&SHARED);
        if ((prot&WRITE_COPY) && !(prot&SHARED)) prot=(prot&~WRITE_COPY)|RW;
        *ent = leaf(*ent & ADDR,prot);
        invalidate(vm, a);
    }
    return true;
}
static bool transfer(Vm *vm, u64 va, void *buf, size_t n, bool write) {
    if (!vm_check(vm, va, n, 0)) return false;
    while (n) {
        u64 off = va % PAGE, chunk = MIN(n, PAGE - off);
        void *p = phys((*pte(vm, va) & ADDR) + off);
        if (write) memcpy(p, buf, chunk);
        else memcpy(buf, p, chunk);
        va += chunk;
        buf = (u8 *)buf + chunk;
        n -= chunk;
    }
    return true;
}
bool vm_put(Vm *vm, u64 va, const void *src, size_t n) {
    return transfer(vm, va, (void *)src, n, true);
}
bool vm_get(Vm *vm, void *dst, u64 va, size_t n) { return transfer(vm, va, dst, n, false); }
bool vm_string(Vm *vm, char *out, size_t max, u64 addr) {
    for (size_t i = 0; i < max; ++i) {
        if (!vm_get(vm, &out[i], addr + i, 1)) return false;
        if (!out[i]) return true;
    }
    return false;
}
bool copyout(u64 dst, const void *src, size_t n) {
    return vm_check(current->vm, dst, n, RW) && vm_put(current->vm, dst, src, n);
}
bool copyin(void *dst, u64 src, size_t n) { return vm_get(current->vm, dst, src, n); }
bool userstr(char *dst, size_t n, u64 addr) { return vm_string(current->vm, dst, n, addr); }

static bool copy_table(Vm *dst, u64 page, int level, u64 prefix) {
    const u64 *table = phys(page);
    for (int i = 0; i < (level == 4 ? 256 : 512); ++i) {
        if (!(table[i] & USER)) continue;
        u64 va = prefix | ((u64)i << (12 + 9 * (level - 1)));
        if (level > 1) {
            if (!copy_table(dst, table[i] & ADDR, level - 1, va)) return false;
        } else if (access_flags(table[i])&SHARED) {
            u64 addr=table[i]&ADDR;
            if (!vm_map_pages(dst,va,&addr,1,access_flags(table[i]))) return false;
        } else {
            if (!vm_map(dst,va,PAGE,access_flags(table[i]))) return false;
            u64 *entry = pte(dst,va);
            memcpy(phys(*entry & ADDR),phys(table[i] & ADDR),PAGE);
        }
    }
    return true;
}
Vm *vm_copy(Vm *src) {
    Vm *dst = vm_create();
    if (!dst) return NULL;
    dst->brk = src->brk;
    dst->brk_base = src->brk_base;
    dst->next = src->next;
    dst->thread_top = src->thread_top;
    if (!copy_table(dst, src->root, 4, 0)) { vm_release(dst); return NULL; }
    memcpy(dst->regions,src->regions,sizeof(dst->regions));
    for (unsigned i=0;i<COUNT(dst->regions);i++) if (dst->regions[i].section) dst->regions[i].section->refs++;
    return dst;
}
