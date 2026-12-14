#include "nt.h"
#include "nt_files.h"
#include "win_command.h"

__declspec(dllimport) _Noreturn void RtlExitUserProcess(unsigned);
__declspec(dllimport) _Noreturn void RtlExitUserThread(unsigned);
__declspec(dllimport) int SfAttachModules(void);
static char *params(void) { return *(char **)(peb()+0x10); }
API _Noreturn void ExitProcess(unsigned code) { RtlExitUserProcess(code); }
API unsigned GetCurrentProcessId(void) { unsigned n; __asm__("movl %%fs:0x20,%0":"=r"(n)); return n; }
API unsigned GetCurrentThreadId(void) { unsigned n; __asm__("movl %%fs:0x24,%0":"=r"(n)); return n; }
API int GetCurrentProcess(void) { return -1; }
API int GetCurrentThread(void) { return -2; }
API unsigned GetLastError(void) { unsigned e; __asm__ volatile("movl %%fs:0x34,%0":"=r"(e)); return e; }
API void SetLastError(unsigned e) { __asm__ volatile("movl %0,%%fs:0x34"::"r"(e):"memory"); }
API unsigned GetStdHandle(unsigned key) {
    unsigned index=-10u-key;
    if (index>2) { SetLastError(87); return -1; }
    return ((unsigned *)(params()+0x18))[index];
}
API unsigned short *GetCommandLineW(void) { return *(unsigned short **)(params()+0x44); }
API unsigned GetACP(void) { return 1252; }
API unsigned GetOEMCP(void) { return 65001; }
int __stdcall WideCharToMultiByte(unsigned,unsigned,const unsigned short *,int,char *,int,const char *,int *);
int __stdcall MultiByteToWideChar(unsigned,unsigned,const char *,int,unsigned short *,int);
static int utf8(const unsigned short *s,char *text,unsigned size) {
    return WideCharToMultiByte(65001,0,s,-1,text,size,0,0)>0;
}
API int CloseHandle(unsigned h) { return !call(NtClose,h); }
static int transfer(unsigned nr,unsigned h,void *data,unsigned n,unsigned *done,void *async) {
    if (async) { SetLastError(50); return 0; }
    uint64_t io[2]={0};
    unsigned rc=call(nr,h,0,0,0,PTR(io),PTR(data),n);
    if (done) *done=io[1];
    if (!rc || rc==0xc0000011) return 1;
    SetLastError(rc==0xc0000008?6:5); return 0;
}
API int WriteFile(unsigned h,void *s,unsigned n,unsigned *done,void *async) { return transfer(NtWriteFile,h,s,n,done,async); }
API int ReadFile(unsigned h,void *s,unsigned n,unsigned *done,void *async) { return transfer(NtReadFile,h,s,n,done,async); }
API int WriteConsoleA(unsigned h,void *s,unsigned n,unsigned *done,void *reserved) { return WriteFile(h,s,n,done,reserved); }
API int ReadConsoleA(unsigned h,void *s,unsigned n,unsigned *done,void *reserved) { return ReadFile(h,s,n,done,reserved); }
API unsigned CreateFileW(const unsigned short *path,unsigned access,unsigned share,void *security,unsigned disposition,unsigned flags,unsigned tpl) {
    const unsigned modes[]={0,2,5,1,3,4};
    if (!path || security || !disposition || disposition>5 || tpl) { SetLastError(87); return -1; }
    unsigned len=0;
    while (path[len] && len<192) len++;
    uint64_t name[]={2*len|((2*len+2)<<16),PTR(path)},attr[]={48,0,PTR(name),64,0,0},io[2],h;
    unsigned rc=call(NtCreateFile,PTR(&h),access,PTR(attr),PTR(io),0,flags,share,modes[disposition],32);
    if (rc) { SetLastError(rc==0xc0000034?2:5); return -1; }
    return h;
}
API unsigned CreateFileA(const unsigned char *path,unsigned access,unsigned share,void *security,unsigned disposition,unsigned flags,unsigned tpl) {
    unsigned short wide[192];
    if (MultiByteToWideChar(65001,0,(const char *)path,-1,wide,192))
        return CreateFileW(wide,access,share,security,disposition,flags,tpl);
    SetLastError(206); return -1;
}
API unsigned GetModuleHandleA(const char *s) { return call(SfModule,0,0,PTR(s)); }
API unsigned GetModuleFileNameA(unsigned h,char *out,unsigned n) { return call(SfModule,3,h,PTR(out),n); }
API unsigned LoadLibraryA(const char *s) {
    unsigned h=call(SfModule,1,0,PTR(s));
    return h && SfAttachModules()?h:0;
}
API unsigned GetProcAddress(unsigned h,const char *s) { return call(SfModule,2,h,PTR(s)); }
/* The loader holds every module until process detach. */
API int FreeLibrary(unsigned h) { char path[192]; return h && GetModuleFileNameA(h,path,sizeof(path)); }
API void *VirtualAlloc(void *addr,unsigned n,unsigned flags,unsigned prot) {
    uint64_t base=PTR(addr),size=n;
    if (call(NtAllocateVirtualMemory,UINT64_MAX,PTR(&base),0,PTR(&size),flags,prot)) return 0;
    return (void *)PTR(base);
}
API int VirtualFree(void *addr,unsigned n,unsigned flags) {
    uint64_t base=PTR(addr),size=n;
    return !call(NtFreeVirtualMemory,UINT64_MAX,PTR(&base),PTR(&size),flags);
}
API int VirtualProtect(void *addr,unsigned n,unsigned flags,unsigned *old) {
    uint64_t base=PTR(addr),size=n;
    return !call(NtProtectVirtualMemory,UINT64_MAX,PTR(&base),PTR(&size),flags,PTR(old));
}
API unsigned VirtualQuery(void *addr,unsigned *out,unsigned n) {
    uint64_t info[6];
    if (n<28 || call(NtQueryVirtualMemory,UINT64_MAX,PTR(addr),0,PTR(info),sizeof(info))) return 0;
    for (int i=0;i<5;i++) out[i]=info[i];
    out[5]=info[4]>>32; out[6]=info[5]; return 28;
}
API void Sleep(unsigned millis) { int64_t t=-10000ll*millis; call(NtDelayExecution,0,PTR(&t)); }
API int QueryPerformanceCounter(void *out) { return !call(NtQueryPerformanceCounter,PTR(out)); }
API int QueryPerformanceFrequency(void *out) { uint64_t now; return !call(NtQueryPerformanceCounter,PTR(&now),PTR(out)); }
API unsigned GetTickCount(void) { uint64_t now; QueryPerformanceCounter(&now); return now/10000; }
API void GetSystemTimeAsFileTime(void *out) { call(NtQuerySystemTime,PTR(out)); }
API void InitializeCriticalSection(unsigned *p) { for (unsigned i=0;i<6;i++) p[i]=0; }
API void DeleteCriticalSection(unsigned *p) { InitializeCriticalSection(p); }
API void EnterCriticalSection(unsigned *p) {
    unsigned tid=GetCurrentThreadId();
    if (__atomic_load_n(p+3,__ATOMIC_RELAXED)!=tid) {
        while (__atomic_exchange_n(p+1,1,__ATOMIC_ACQUIRE)) Sleep(1);
        __atomic_store_n(p+3,tid,__ATOMIC_RELAXED);
    }
    p[2]++;
}
API void LeaveCriticalSection(unsigned *p) {
    if (!--p[2]) { __atomic_store_n(p+3,0,__ATOMIC_RELAXED); __atomic_store_n(p+1,0,__ATOMIC_RELEASE); }
}
static void **tls(void) {
    char *teb; __asm__("movl %%fs:0x18,%0":"=r"(teb));
    return (void **)(teb+0x100);
}
static unsigned char used[64];
API unsigned TlsAlloc(void) {
    for (unsigned i=0;i<64;i++) if (!__atomic_exchange_n(used+i,1,__ATOMIC_ACQUIRE)) { tls()[i]=0; return i; }
    return -1;
}
API int TlsSetValue(unsigned i,void *v) { if (i>=64 || !used[i]) return 0; tls()[i]=v; return 1; }
API void *TlsGetValue(unsigned i) { SetLastError(i<64 && used[i]?0:87); return i<64 && used[i]?tls()[i]:0; }
API int TlsFree(unsigned i) { return i<64 && __atomic_exchange_n(used+i,0,__ATOMIC_RELEASE); }
API void *SetUnhandledExceptionFilter(void *handler) { static void *filter; void *old=filter; filter=handler; return old; }

API unsigned WaitForSingleObject(unsigned h,unsigned ms) {
    int64_t timeout=-10000ll*ms;
    unsigned rc=call(NtWaitForSingleObject,h,0,ms==UINT32_MAX?0:PTR(&timeout));
    if (rc>=0x80000000) { SetLastError(6); return -1; }
    return rc;
}
API _Noreturn void ExitThread(unsigned code) { RtlExitUserThread(code); }
API unsigned ResumeThread(unsigned h) {
    unsigned n; return call(NtResumeThread,h,PTR(&n))?UINT32_MAX:n;
}
API unsigned SuspendThread(unsigned h) {
    unsigned n; return call(NtSuspendThread,h,PTR(&n))?UINT32_MAX:n;
}
API unsigned CreateThread(void *security,unsigned stack,void *entry,void *arg,unsigned flags,unsigned *tid) {
    uint64_t h,info[6];
    if (security || stack>512*1024 || (flags&~4u)) { SetLastError(50); return 0; }
    if (call(NtCreateThreadEx,PTR(&h),0,0,UINT64_MAX,PTR(entry),PTR(arg),1)) { SetLastError(8); return 0; }
    if (tid && !call(NtQueryInformationThread,h,0,PTR(info),sizeof(info))) *tid=info[3];
    if (!(flags&4)) ResumeThread(h);
    return h;
}
API int GetExitCodeThread(unsigned h,unsigned *code) {
    uint64_t info[6];
    if (!code || call(NtQueryInformationThread,h,0,PTR(info),sizeof(info))) return 0;
    *code=info[0]; return 1;
}
API int GetExitCodeProcess(unsigned h,unsigned *code) { return !call(SfExitCode,h,PTR(code)); }
API int IsWow64Process(unsigned h,int *out) {
    uint64_t addr;
    if (!out || call(NtQueryInformationProcess,h==UINT32_MAX?UINT64_MAX:h,26,PTR(&addr),8)) return 0;
    *out=addr!=0; return 1;
}
API int GetBinaryTypeA(const char *name,unsigned *type) {
    return !call(SfPath,SF_BINARY,PTR(name),PTR(type));
}
API int GetBinaryTypeW(const unsigned short *name,unsigned *type) {
    char text[192]; return name && utf8(name,text,sizeof(text)) && GetBinaryTypeA(text,type);
}
/* SfSpawn consumes 64-bit pointer vectors and returns two 64-bit handles. */
static int spawn(const char *app,char *cmd,void *pa,void *ta,int inherit,unsigned flags,void *env,
                 const char *dir,unsigned *si,unsigned *out) {
    if (!si || !out || (!app && !cmd) || pa || ta || env || (flags&~(4u|8u|0x08000000u))) {
        SetLastError(50); return 0;
    }
    char full[192],*words[65],**vars=(char **)(params()+PE_ENVP);
    uint64_t argv[65]={0},envp[65]={0},result[3];
    const char *path=0;
    int n=cmd && *cmd?win_split(cmd,words,64):0;
    if (!n && !app) { SetLastError(87); return 0; }
    if (!n) argv[0]=PTR(app);
    for (int i=0;i<n;i++) argv[i]=PTR(words[i]);
    for (int i=0;i<64 && vars[i];i++) {
        envp[i]=PTR(vars[i]);
        const char *p=vars[i];
        if (p[0]=='P' && p[1]=='A' && p[2]=='T' && p[3]=='H' && p[4]=='=') path=p+5;
    }
    if (call(SfPath,SF_SEARCH,PTR(app?app:words[0]),PTR(full),PTR(path))) { SetLastError(2); return 0; }
    int explicit_stdio=!!(si[11]&0x100),detached=!!(flags&(8|0x08000000));
    if (explicit_stdio && !inherit) { SetLastError(87); return 0; }
    SfSpawnInfo req={.path=PTR(full),.cwd=PTR(dir),.argv=PTR(argv),.env=PTR(envp),.inherit=inherit,
        .flags=(flags&4?SF_SPAWN_SUSPENDED:0)|(detached?SF_SPAWN_DETACHED:0)|
               (explicit_stdio?SF_SPAWN_EXPLICIT_STDIO:0)};
    for (unsigned i=0;i<3;i++) req.stdio[i]=explicit_stdio?si[14+i]:detached?0:GetStdHandle(-10u-i);
    unsigned rc=call(SfSpawn,PTR(&req),PTR(result));
    if (rc) { SetLastError(rc==0xc000007b?193:rc==0xc0000034?2:5); return 0; }
    out[0]=result[0]; out[1]=result[1]; out[2]=result[2]; out[3]=result[2]>>32;
    return 1;
}
API int CreateProcessA(const char *app,const char *cmd,void *pa,void *ta,int inherit,unsigned flags,
                       void *env,const char *dir,unsigned *si,unsigned *out) {
    char *line=VirtualAlloc(0,65536,0x3000,4);
    if (!line) return 0;
    unsigned n=0;
    if (cmd) while (n<65535 && cmd[n]) { line[n]=cmd[n]; n++; }
    line[n]=0;
    int ok=n<65535 && spawn(app,line,pa,ta,inherit,flags,env,dir,si,out);
    VirtualFree(line,0,0x8000); return ok;
}
API int CreateProcessW(const unsigned short *app,const unsigned short *cmd,void *pa,void *ta,int inherit,unsigned flags,
                       void *env,const unsigned short *dir,unsigned *si,unsigned *out) {
    char name[192],cwd[192],*line=VirtualAlloc(0,65536,0x3000,4);
    if (!line) return 0;
    int ok=(!app || utf8(app,name,sizeof(name))) && (!dir || utf8(dir,cwd,sizeof(cwd))) &&
           (!cmd || utf8(cmd,line,65536)) && spawn(app?name:0,cmd?line:0,pa,ta,inherit,flags,env,dir?cwd:0,si,out);
    VirtualFree(line,0,0x8000); return ok;
}
