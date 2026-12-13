#include "pe_start.h"

typedef void (*Callback)(void *,unsigned,void *);
typedef int (*DllMain)(void *,unsigned,void *);
enum { PROCESS_DETACH, PROCESS_ATTACH, THREAD_ATTACH, THREAD_DETACH };
_Noreturn void NtTerminateThread(void *,unsigned);
_Noreturn void NtTerminateProcess(void *,unsigned);

static unsigned attached;
static PeStart *startup(void) {
    char *peb;
    __asm__("movq %%gs:0x60,%0" : "=r"(peb));
    return (PeStart *)(peb+PE_START_OFFSET);
}
static void init_tls(void) {
    char *teb;
    __asm__("movq %%gs:0x30,%0" : "=r"(teb));
    char **slots = (char **)(teb+PE_TLS_VECTOR);
    PeStart *start = startup();
    for (unsigned i = 0; i < start->count; ++i) {
        PeModule *m = &start->modules[i];
        if (!m->tls_offset) continue;
        slots[i] = teb + m->tls_offset;
        /* Fresh TEB pages are zeroed, including the TLS zero-fill area. */
        for (unsigned j = 0; j < m->initial_size; ++j) slots[i][j] = ((char *)m->initial_data)[j];
    }
}
static int notify(unsigned index, unsigned reason) {
    PeModule *m = &startup()->modules[index];
    void *base = (void *)m->base;
    void *reserved = reason <= PROCESS_ATTACH ? (void *)1 : 0;
    if (m->callbacks) {
        for (Callback *cb = (Callback *)m->callbacks; *cb; ++cb) (*cb)(base,reason,reserved);
    }
    return !m->entry || ((DllMain)m->entry)(base,reason,reserved);
}
_Noreturn void RtlExitUserProcess(unsigned code) {
    while (attached) notify(--attached,PROCESS_DETACH);
    NtTerminateProcess((void *)-1,code);
}
_Noreturn void RtlExitUserThread(unsigned code) {
    for (unsigned i = attached; i; --i) notify(i-1,THREAD_DETACH);
    NtTerminateThread((void *)-2,code);
}
_Noreturn void RtlUserProcessStart(void) {
    PeStart *start = startup();
    init_tls();
    for (; attached < start->count; ++attached)
        if (!notify(attached,PROCESS_ATTACH)) RtlExitUserProcess(0xc0000142);
    unsigned (*entry)(void) = (void *)start->executable;
    RtlExitUserProcess(entry());
}
_Noreturn void RtlUserThreadStart(unsigned (*entry)(void *), void *arg) {
    init_tls();
    for (unsigned i = 0; i < attached; ++i) notify(i,THREAD_ATTACH);
    RtlExitUserThread(entry(arg));
}
