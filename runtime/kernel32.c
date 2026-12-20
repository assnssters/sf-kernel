#include <stdint.h>
#include <stddef.h>
#include "pe_start.h"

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
__declspec(dllimport) Dword RtlNtStatusToDosError(int);
IMPORT NtCreateThreadEx(Handle *,Dword,void *,Handle,void *,void *,Dword,Size,Size,Size,void *);
IMPORT NtQueryInformationThread(Handle,Dword,void *,Dword,Dword *);
IMPORT NtWaitForSingleObject(Handle,int,int64_t *);
IMPORT NtDelayExecution(int,int64_t *);
int MultiByteToWideChar(Dword,Dword,const char *,int,uint16_t *,int);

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
static char *parameters(void) {
    char *peb;
    __asm__("movq %%gs:0x60,%0" : "=r"(peb));
    return *(char **)(peb+0x20);
}
Handle *standard_handles(void) { return (Handle *)(parameters()+PE_STDIO); }
EXPORT Handle GetStdHandle(Dword n) {
    unsigned i=(Dword)-10-n;
    if (i>=3) { SetLastError(87); return (Handle)-1; }
    return standard_handles()[i];
}
EXPORT int SetStdHandle(Dword n,Handle h) {
    unsigned i=(Dword)-10-n;
    if (i>=3) { SetLastError(87); return 0; }
    standard_handles()[i]=h; return 1;
}
EXPORT int CloseHandle(Handle h) {
    Dword status=NtClose(h);
    if (status) SetLastError(status==0xc0000008?6:5);
    return !status;
}
typedef struct { Io result; Size offset; Handle event; } Overlapped;
int SetEvent(Handle);
static int transfer(Handle h,void *data,Dword n,Dword *done,Overlapped *async,int write) {
    Io io = {0};
    Size *at=async?&async->offset:NULL;
    int rc=write?NtWriteFile(h,NULL,NULL,NULL,&io,data,n,at,NULL):NtReadFile(h,NULL,NULL,NULL,&io,data,n,at,NULL);
    if (done) *done = io.count;
    if (async) {
        async->result=(Io){(Dword)rc,io.count};
        if (async->event) SetEvent((Handle)((Size)async->event&~1ull));
    }
    if (!rc || (!async && (Dword)rc==0xc0000011)) return 1;
    SetLastError(RtlNtStatusToDosError(rc));
    /* Processed Ctrl+C completes a synchronous console read with zero
     * bytes and ERROR_OPERATION_ABORTED in the calling thread's TEB. */
    return !write && !async && (Dword)rc==0xc0000120;
}
EXPORT int WriteFile(Handle h,const void *data,Dword n,Dword *done,void *async) {
    return transfer(h,(void *)data,n,done,async,1);
}
EXPORT int ReadFile(Handle h,void *data,Dword n,Dword *done,void *async) {
    return transfer(h,data,n,done,async,0);
}
typedef struct { Dword length; void *descriptor; int inherit; } Security;
EXPORT Handle CreateFileW(const uint16_t *path,Dword access,Dword share,Security *security,
                          Dword disposition,Dword flags,Handle tpl) {
    (void)tpl;
    static const Dword modes[] = {0,2,5,1,3,4};
    if (!path || !disposition || disposition > 5) return (Handle)-1;
    unsigned len = 0;
    while (path[len]) ++len;
    Unicode name = {2*len,2*len+2,(uint16_t *)path};
    if (security && (security->length<sizeof(*security) || security->descriptor)) {
        SetLastError(50); return (Handle)-1;
    }
    Attributes attr = {sizeof(attr),NULL,&name,64 | (security && security->inherit ? 2 : 0),NULL,NULL};
    Io io;
    Handle h;
    Dword options=32 | (flags&0x200000); /* FILE_OPEN_REPARSE_POINT */
    if (flags&0x04000000) { access|=0x10000; options|=0x1000; } /* FILE_FLAG_DELETE_ON_CLOSE */
    int rc = NtCreateFile(&h,access,&attr,&io,NULL,flags,share,modes[disposition],options,NULL,0);
    if (rc) { SetLastError((Dword)rc==0xc0000035?80:RtlNtStatusToDosError(rc)); return (Handle)-1; }
    if (disposition==2 || disposition==4) SetLastError(io.count==1?183:0);
    return h;
}
EXPORT Handle CreateFileA(const char *path,Dword access,Dword share,void *security,
                          Dword disposition,Dword flags,Handle tpl) {
    uint16_t w[192];
    if (!MultiByteToWideChar(65001,8,path,-1,w,192)) return (Handle)-1;
    return CreateFileW(w,access,share,security,disposition,flags,tpl);
}
static int memory_status(int status) {
    if (status) SetLastError(RtlNtStatusToDosError(status));
    return status==0;
}
EXPORT void *VirtualAlloc(void *base,Size bytes,Dword flags,Dword prot) {
    return memory_status(NtAllocateVirtualMemory(PROCESS,&base,0,&bytes,flags,prot))?base:NULL;
}
EXPORT int VirtualFree(void *base,Size bytes,Dword flags) {
    return memory_status(NtFreeVirtualMemory(PROCESS,&base,&bytes,flags));
}
EXPORT int VirtualProtect(void *base,Size bytes,Dword flags,Dword *old) {
    return memory_status(NtProtectVirtualMemory(PROCESS,&base,&bytes,flags,old));
}
EXPORT Size VirtualQuery(const void *base,void *info,Size bytes) {
    Size used;
    return memory_status(NtQueryVirtualMemory(PROCESS,base,0,info,bytes,&used))?used:0;
}
EXPORT Handle CreateThread(void *sec,Size size,void *start,void *arg,Dword flags,Dword *tid) {
    Handle thread;
    if ((flags&~0x10004u) || NtCreateThreadEx(&thread,0x1fffff,sec,PROCESS,start,arg,!!(flags&4),0,size,0,NULL)) return NULL;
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
    if (rc < 0) { SetLastError((Dword)rc==0xc0000008?6:(Dword)rc==0xc0000022?5:87); return UINT32_MAX; }
    return (Dword)rc;
}
EXPORT void Sleep(Dword ms) {
    int64_t interval = -(int64_t)ms * 10000;
    NtDelayExecution(0,&interval);
}
typedef struct { Dword owner, depth; } Critical;
EXPORT void InitializeCriticalSection(Critical *c) { c->owner = c->depth = 0; }
EXPORT void DeleteCriticalSection(Critical *c) { InitializeCriticalSection(c); }
EXPORT int TryEnterCriticalSection(Critical *c) {
    Dword id=GetCurrentThreadId(),zero=0;
    if (__atomic_load_n(&c->owner,__ATOMIC_RELAXED)!=id &&
        !__atomic_compare_exchange_n(&c->owner,&zero,id,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) return 0;
    ++c->depth; return 1;
}
EXPORT void EnterCriticalSection(Critical *c) {
    while (!TryEnterCriticalSection(c)) Sleep(1);
}
EXPORT void LeaveCriticalSection(Critical *c) {
    if (!--c->depth) __atomic_store_n(&c->owner,0,__ATOMIC_RELEASE);
}
static Handle *local_slots(void) { return (Handle *)((char *)error_ptr()+0x98); }
static uint64_t allocated;
EXPORT Dword TlsAlloc(void) {
    for (Dword i=0;i<64;i++) {
        uint64_t bit=1ull<<i;
        if (!(__atomic_fetch_or(&allocated,bit,__ATOMIC_RELAXED)&bit)) { local_slots()[i]=NULL; return i; }
    }
    SetLastError(259); return UINT32_MAX;
}
EXPORT int TlsFree(Dword i) {
    if (i>=64) return 0;
    uint64_t bit=1ull<<i;
    return !!(__atomic_fetch_and(&allocated,~bit,__ATOMIC_RELAXED)&bit);
}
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
    return *(uint16_t **)(parameters()+0x78);
}
EXPORT int MulDiv(int number,int numerator,int denominator) {
    if (denominator==0) { SetLastError(87); return 0; }
    return (int)((int64_t)number * numerator / denominator);
}
EXPORT Dword GetPriorityClass(Handle h) {
    (void)h;
    return 0x00000020; /* NORMAL_PRIORITY_CLASS */
}
typedef struct { Dword size,major,minor,build,platform; uint16_t csd[128]; } SfVersionInfo;
EXPORT int GetVersionExW(SfVersionInfo *lpVersionInformation) {
    if (!lpVersionInformation || lpVersionInformation->size < sizeof(*lpVersionInformation)) {
        SetLastError(87); return 0;
    }
    lpVersionInformation->major = 10;
    lpVersionInformation->minor = 0;
    lpVersionInformation->build = 19041;
    lpVersionInformation->platform = 2; /* VER_PLATFORM_WIN32_NT */
    return 1;
}
EXPORT int WriteProcessMemory(Handle hProcess,const void *lpBaseAddress,void *lpBuffer,Size nSize,Size *lpNumberOfBytesWritten) {
    (void)hProcess; (void)lpBaseAddress; (void)lpBuffer; (void)nSize; (void)lpNumberOfBytesWritten;
    SetLastError(50); return 0;
}
