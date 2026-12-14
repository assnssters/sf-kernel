#include "nt.h"

typedef void (__stdcall *Callback)(void *,unsigned,void *);
typedef int (__stdcall *DllMain)(void *,unsigned,void *);
_Static_assert(sizeof(PeModule)==40 && __builtin_offsetof(PeStart,modules)==16,"startup layout");
static unsigned attached;
static int notify(PeModule *m,unsigned reason) {
    void *base=(void *)PTR(m->base);
    void *reserved=reason<2?(void *)1:0;
    if (m->callbacks) for (Callback *cb=(void *)PTR(m->callbacks);*cb;cb++) (*cb)(base,reason,reserved);
    return !m->entry || ((DllMain)PTR(m->entry))(base,reason,reserved);
}
EXPORT _Noreturn void RtlExitUserProcess(unsigned code) {
    PeStart *start=(void *)(peb()+PE_START_OFFSET);
    while (attached) notify(&start->modules[--attached],0);
    call(NtTerminateProcess,UINT64_MAX,code);
    __builtin_unreachable();
}
static void init_tls(unsigned first) {
    PeStart *start=(void *)(peb()+PE_START_OFFSET);
    char *teb;
    __asm__("movl %%fs:0x18,%0":"=r"(teb));
    char **slots=(void *)(teb+PE_TLS_VECTOR);
    for (unsigned i=first;i<start->count;i++) {
        PeModule *m=&start->modules[i];
        if (!m->tls_offset) continue;
        slots[i]=teb+m->tls_offset;
        for (unsigned j=0;j<m->initial_size;j++) slots[i][j]=((char *)PTR(m->initial_data))[j];
    }
}
EXPORT int SfAttachModules(void) {
    PeStart *start=(void *)(peb()+PE_START_OFFSET);
    init_tls(attached);
    while (attached<start->count) if (!notify(&start->modules[attached++],1)) return 0;
    return 1;
}
EXPORT _Noreturn void RtlExitUserThread(unsigned code) {
    PeStart *start=(void *)(peb()+PE_START_OFFSET);
    for (unsigned i=attached;i;i--) notify(&start->modules[i-1],3);
    call(NtTerminateThread,UINT64_MAX-1,code);
    __builtin_unreachable();
}
EXPORT _Noreturn void RtlUserThreadStart(unsigned (__stdcall *entry)(void *),void *arg) {
    PeStart *start=(void *)(peb()+PE_START_OFFSET);
    init_tls(0);
    for (unsigned i=0;i<attached;i++) notify(&start->modules[i],2);
    RtlExitUserThread(entry(arg));
}
EXPORT _Noreturn void RtlUserProcessStart(void) {
    PeStart *start=(void *)(peb()+PE_START_OFFSET);
    if (!SfAttachModules()) RtlExitUserProcess(0xc0000142);
    unsigned (*entry)(void)=(void *)PTR(start->executable);
    RtlExitUserProcess(entry());
}
