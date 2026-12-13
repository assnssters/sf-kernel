#include <stdint.h>
#include <stddef.h>

typedef void *Handle;
typedef uint32_t Dword;
typedef uint64_t Size;
typedef struct { uint16_t length, max; uint16_t *buf; } Unicode;
typedef struct { Size size; Handle root; Unicode *name; Size flags; void *security, *qos; } Attributes;
typedef struct { Size status, count; } Io;
#define IMPORT __declspec(dllimport) int
#define EXPORT __declspec(dllexport)
#define PROCESS ((Handle)-1)
IMPORT NtWriteFile(Handle,Handle,void *,void *,Io *,const void *,Dword,void *,void *);
IMPORT NtReadFile(Handle,Handle,void *,void *,Io *,void *,Dword,void *,void *);
IMPORT NtCreateFile(Handle *,Dword,Attributes *,Io *,void *,Dword,Dword,Dword,Dword,void *,Dword);
IMPORT NtClose(Handle);
__declspec(dllimport) _Noreturn void RtlExitUserProcess(Dword);
__declspec(dllimport) _Noreturn void RtlExitUserThread(Dword);
IMPORT NtAllocateVirtualMemory(Handle,void **,Size,Size *,Dword,Dword);
IMPORT NtFreeVirtualMemory(Handle,void **,Size *,Dword);
IMPORT NtQueryVirtualMemory(Handle,const void *,Dword,void *,Size,Size *);
IMPORT NtProtectVirtualMemory(Handle,void **,Size *,Dword,Dword *);
IMPORT NtCreateThreadEx(Handle *,Dword,void *,Handle,void *,void *,Dword,Size,Size,Size,void *);
IMPORT NtQueryInformationThread(Handle,Dword,void *,Dword,Dword *);
IMPORT NtWaitForSingleObject(Handle,int,int64_t *);
IMPORT NtCreateMutant(Handle *,Dword,void *,int);
IMPORT NtReleaseMutant(Handle,int *);
IMPORT NtDelayExecution(int,int64_t *);

static Dword *error_ptr(void) {
    char *teb;
    __asm__("movq %%gs:0x30,%0" : "=r"(teb));
    return (Dword *)(teb+0x68);
}
EXPORT Dword GetLastError(void) { return *error_ptr(); }
EXPORT void SetLastError(Dword e) { *error_ptr() = e; }
EXPORT Dword GetCurrentProcessId(void) {
    Dword pid;
    __asm__("movl %%gs:0x40,%0" : "=r"(pid));
    return pid;
}
EXPORT Dword GetCurrentThreadId(void) {
    Dword tid;
    __asm__("movl %%gs:0x48,%0" : "=r"(tid));
    return tid;
}
EXPORT Handle GetCurrentProcess(void) { return PROCESS; }
EXPORT void ExitProcess(Dword code) { RtlExitUserProcess(code); }
EXPORT void ExitThread(Dword code) { RtlExitUserThread(code); }
EXPORT Handle GetStdHandle(Dword n) {
    return n == (Dword)-10 ? (Handle)4 : n == (Dword)-11 ? (Handle)8 : n == (Dword)-12 ? (Handle)12 : NULL;
}
EXPORT int CloseHandle(Handle h) { return NtClose(h) == 0; }
EXPORT int WriteFile(Handle h,const void *data,Dword n,Dword *done,void *async) {
    Io io = {0};
    if (async) return 0;
    int rc = NtWriteFile(h,NULL,NULL,NULL,&io,data,n,NULL,NULL);
    if (done) *done = io.count;
    return rc == 0;
}
EXPORT int ReadFile(Handle h,void *data,Dword n,Dword *done,void *async) {
    Io io = {0};
    if (async) return 0;
    int rc = NtReadFile(h,NULL,NULL,NULL,&io,data,n,NULL,NULL);
    if (done) *done = io.count;
    return !rc || (Dword)rc == 0xc0000011;
}
EXPORT Handle CreateFileW(const uint16_t *path,Dword access,Dword share,void *security,
                          Dword disposition,Dword flags,Handle tpl) {
    (void)tpl;
    static const Dword modes[] = {0,2,5,1,3,4};
    if (!path || !disposition || disposition > 5) return (Handle)-1;
    unsigned len = 0;
    while (path[len]) ++len;
    Unicode name = {2*len,2*len+2,(uint16_t *)path};
    Attributes attr = {sizeof(attr),NULL,&name,64,security,NULL};
    Io io;
    Handle h;
    int rc = NtCreateFile(&h,access,&attr,&io,NULL,flags,share,modes[disposition],32,NULL,0);
    if (rc) { SetLastError((Dword)rc == 0xc0000034 ? 2 : 5); return (Handle)-1; }
    return h;
}
EXPORT Handle CreateFileA(const char *path,Dword access,Dword share,void *security,
                          Dword disposition,Dword flags,Handle tpl) {
    uint16_t w[192];
    unsigned i = 0;
    if (!path) return (Handle)-1;
    while (path[i] && i < 191) { w[i] = (unsigned char)path[i]; ++i; }
    if (path[i]) return (Handle)-1;
    w[i] = 0;
    return CreateFileW(w,access,share,security,disposition,flags,tpl);
}
EXPORT void *VirtualAlloc(void *base,Size bytes,Dword flags,Dword prot) {
    if (NtAllocateVirtualMemory(PROCESS,&base,0,&bytes,flags,prot)) return NULL;
    return base;
}
EXPORT int VirtualFree(void *base,Size bytes,Dword flags) {
    return NtFreeVirtualMemory(PROCESS,&base,&bytes,flags) == 0;
}
EXPORT int VirtualProtect(void *base,Size bytes,Dword flags,Dword *old) {
    return NtProtectVirtualMemory(PROCESS,&base,&bytes,flags,old) == 0;
}
EXPORT Size VirtualQuery(const void *base,void *info,Size bytes) {
    Size used;
    return NtQueryVirtualMemory(PROCESS,base,0,info,bytes,&used) ? 0 : used;
}
EXPORT Handle CreateThread(void *sec,Size size,void *start,void *arg,Dword flags,Dword *tid) {
    Handle thread;
    if (NtCreateThreadEx(&thread,0x1fffff,sec,PROCESS,start,arg,flags,0,size,0,NULL)) return NULL;
    if (tid) {
        Size info[6];
        if (NtQueryInformationThread(thread,0,info,sizeof(info),NULL)) { NtClose(thread); return NULL; }
        *tid = info[3];
    }
    return thread;
}
EXPORT Dword WaitForSingleObject(Handle thread,Dword ms) {
    int64_t interval = -(int64_t)ms * 10000;
    int rc = NtWaitForSingleObject(thread,0,ms == UINT32_MAX ? NULL : &interval);
    return rc < 0 ? UINT32_MAX : (Dword)rc;
}
EXPORT Handle CreateMutexA(void *security,int owner,const char *name) {
    Handle h;
    if (security || name || NtCreateMutant(&h,0x1f0001,NULL,owner)) return NULL;
    return h;
}
EXPORT int ReleaseMutex(Handle h) { return NtReleaseMutant(h,NULL) == 0; }
EXPORT void Sleep(Dword ms) {
    int64_t interval = -(int64_t)ms * 10000;
    NtDelayExecution(0,&interval);
}
typedef struct { Dword owner, depth; } Critical;
EXPORT void InitializeCriticalSection(Critical *c) { c->owner = c->depth = 0; }
EXPORT void DeleteCriticalSection(Critical *c) { InitializeCriticalSection(c); }
EXPORT void EnterCriticalSection(Critical *c) {
    Dword id = GetCurrentThreadId();
    while (__atomic_load_n(&c->owner,__ATOMIC_RELAXED) != id) {
        Dword zero = 0;
        if (__atomic_compare_exchange_n(&c->owner,&zero,id,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) break;
        Sleep(1);
    }
    ++c->depth;
}
EXPORT void LeaveCriticalSection(Critical *c) {
    if (!--c->depth) __atomic_store_n(&c->owner,0,__ATOMIC_RELEASE);
}
static Handle filter;
EXPORT Handle SetUnhandledExceptionFilter(Handle f) {
    Handle prior = filter;
    filter = f;
    return prior;
}
static Handle *local_slots(void) { return (Handle *)((char *)error_ptr()+0x98); }
EXPORT Handle TlsGetValue(Dword index) {
    if (index >= 64) { SetLastError(87); return NULL; }
    SetLastError(0);
    return local_slots()[index];
}
EXPORT int TlsSetValue(Dword index,Handle ptr) {
    if (index >= 64) return 0;
    local_slots()[index] = ptr;
    return 1;
}
EXPORT uint16_t *GetCommandLineW(void) {
    char *peb;
    __asm__("movq %%gs:0x60,%0" : "=r"(peb));
    char *params = *(char **)(peb+0x20);
    return *(uint16_t **)(params+0x78);
}
