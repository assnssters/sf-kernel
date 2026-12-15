#include "pe_start.h"

typedef void (*Callback)(void *,unsigned,void *);
typedef int (*DllMain)(void *,unsigned,void *);
enum { PROCESS_DETACH, PROCESS_ATTACH, THREAD_ATTACH, THREAD_DETACH };
_Noreturn void NtTerminateThread(void *,unsigned);
_Noreturn void NtTerminateProcess(void *,unsigned);

static unsigned attached;
/* No fiber switches yet. Each thread owns one FLS value per live index.
 * Detach values under the lock, then run user callbacks outside it. */
typedef void (*Destructor)(void *);
static struct { unsigned tid; void *values[64]; } locals[24];
static struct { int used; Destructor destroy; } fls[64];
static unsigned guard;
static void acquire(void) { while (__atomic_exchange_n(&guard,1,__ATOMIC_ACQUIRE)) __asm__("pause"); }
static void release(void) { __atomic_store_n(&guard,0,__ATOMIC_RELEASE); }
static void error(unsigned code) { __asm__ volatile("movl %0,%%gs:0x68"::"r"(code):"memory"); }
static int thread_slot(int create) {
    unsigned tid;
    __asm__("movl %%gs:0x48,%0":"=r"(tid));
    int free=-1;
    for (int i=0;i<24;i++) {
        if (locals[i].tid==tid) return i;
        if (!locals[i].tid) free=i;
    }
    if (!create || free<0) return -1;
    locals[free].tid=tid; return free;
}
unsigned FlsAlloc(Destructor destroy) {
    acquire();
    for (unsigned i=0;i<64;i++) if (!fls[i].used) {
        fls[i].destroy=destroy; fls[i].used=1; release(); return i;
    }
    release(); error(259); return ~0u;
}
int FlsFree(unsigned i) {
    void *values[24];
    acquire();
    if (i>=64 || !fls[i].used) { release(); error(87); return 0; }
    Destructor fn=fls[i].destroy;
    fls[i].used=0;
    for (unsigned j=0;j<24;j++) { values[j]=locals[j].values[i]; locals[j].values[i]=0; }
    release();
    if (fn) for (unsigned j=0;j<24;j++) if (values[j]) fn(values[j]);
    return 1;
}
void *FlsGetValue(unsigned i) {
    acquire();
    if (i>=64 || !fls[i].used) { release(); error(87); return 0; }
    int slot=thread_slot(0);
    void *p=slot<0?0:locals[slot].values[i];
    release(); error(0); return p;
}
int FlsSetValue(unsigned i,void *value) {
    acquire();
    if (i>=64 || !fls[i].used) { release(); error(87); return 0; }
    int slot=thread_slot(1);
    if (slot>=0) locals[slot].values[i]=value;
    release(); return slot>=0;
}
static void detach_fls(void) {
    acquire();
    int slot=thread_slot(0);
    if (slot>=0) {
        for (unsigned i=0;i<64;i++) {
            void *v=locals[slot].values[i]; locals[slot].values[i]=0;
            Destructor fn=fls[i].destroy;
            if (v && fn) { release(); fn(v); acquire(); }
        }
        locals[slot].tid=0;
    }
    release();
}
static PeStart *startup(void) {
    char *peb;
    __asm__("movq %%gs:0x60,%0" : "=r"(peb));
    return (PeStart *)(peb+PE_START_OFFSET);
}
static void init_tls(unsigned first) {
    char *teb;
    __asm__("movq %%gs:0x30,%0" : "=r"(teb));
    char **slots = (char **)(teb+PE_TLS_VECTOR);
    PeStart *start = startup();
    for (unsigned i = first; i < start->count; ++i) {
        PeModule *m = &start->modules[i];
        if (!m->tls_offset) continue;
        slots[i] = teb + m->tls_offset;
        /* Fresh TEB pages are zeroed, including the TLS zero-fill area. */
        for (unsigned j = 0; j < m->initial_size; ++j) slots[i][j] = ((char *)m->initial_data)[j];
    }
}
static unsigned char no_thread_calls[PE_MODULES];
int DisableThreadLibraryCalls(void *module) {
    PeStart *start=startup();
    for (unsigned i=0;i<start->count;i++) if ((void *)start->modules[i].base==module) {
        if (start->modules[i].tls_offset || start->modules[i].callbacks) { error(87); return 0; }
        __atomic_store_n(no_thread_calls+i,1,__ATOMIC_RELEASE);
        return 1;
    }
    error(126); return 0;
}
static int notify(unsigned index, unsigned reason) {
    if (reason>=THREAD_ATTACH && __atomic_load_n(no_thread_calls+index,__ATOMIC_ACQUIRE)) return 1;
    PeModule *m = &startup()->modules[index];
    void *base = (void *)m->base;
    void *reserved = reason <= PROCESS_ATTACH ? (void *)1 : 0;
    if (m->callbacks) {
        for (Callback *cb = (Callback *)m->callbacks; *cb; ++cb) (*cb)(base,reason,reserved);
    }
    return !m->entry || ((DllMain)m->entry)(base,reason,reserved);
}
int SfAttachModules(void) {
    PeStart *start=startup();
    init_tls(attached);
    while (attached<start->count) {
        unsigned index=attached++;
        if (!notify(index,PROCESS_ATTACH)) return 0;
    }
    return 1;
}
_Noreturn void RtlExitUserProcess(unsigned code) {
    detach_fls();
    while (attached) notify(--attached,PROCESS_DETACH);
    NtTerminateProcess((void *)-1,code);
}
_Noreturn void RtlExitUserThread(unsigned code) {
    detach_fls();
    for (unsigned i = attached; i; --i) notify(i-1,THREAD_DETACH);
    NtTerminateThread((void *)-2,code);
}
_Noreturn void RtlUserProcessStart(void) {
    PeStart *start = startup();
    if (!SfAttachModules()) RtlExitUserProcess(0xc0000142);
    unsigned (*entry)(void) = (void *)start->executable;
    RtlExitUserProcess(entry());
}
_Noreturn void RtlUserThreadStart(unsigned (*entry)(void *), void *arg) {
    init_tls(0);
    for (unsigned i = 0; i < attached; ++i) notify(i,THREAD_ATTACH);
    RtlExitUserThread(entry(arg));
}
