#include "win.h"
#include <cpuid.h>

IMPORT LONG SfProcessTimes(HANDLE,FILETIME *);
IMPORT LONG SfConsole(HANDLE,ULONG_PTR,void *);
IMPORT LONG NtGetContextThread(HANDLE,CONTEXT *);
IMPORT LONG NtSetContextThread(HANDLE,const CONTEXT *);
IMPORT LONG NtSuspendThread(HANDLE,DWORD *);
IMPORT LONG NtResumeThread(HANDLE,DWORD *);
IMPORT LONG NtQueryInformationThread(HANDLE,DWORD,void *,DWORD,DWORD *);

static HMODULE module(LPCSTR path,BOOL load) {
    HMODULE h=(HMODULE)SfModule(load,NULL,path,0);
    if (!h) { SetLastError(ERROR_MOD_NOT_FOUND); return NULL; }
    if (load && !SfAttachModules()) { SetLastError(ERROR_DLL_INIT_FAILED); return NULL; }
    return h;
}
EXPORT HMODULE WINAPI GetModuleHandleA(LPCSTR name) { return module(name,FALSE); }
EXPORT HMODULE WINAPI GetModuleHandleW(LPCWSTR name) {
    char s[PATH_CAP]; return !name?module(NULL,FALSE):narrow(name,s)?module(s,FALSE):NULL;
}
EXPORT BOOL WINAPI GetModuleHandleExW(DWORD flags,LPCWSTR name,HMODULE *out) {
    if (!out || flags&~7u || (flags&3)==3) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (flags&GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) {
        *out=RtlPcToFileHeader((void *)name,(void **)out);
        if (!*out) SetLastError(ERROR_MOD_NOT_FOUND);
    } else *out=GetModuleHandleW(name);
    return *out!=NULL;
}
EXPORT void WINAPI FreeLibraryAndExitThread(HMODULE h,DWORD code) { FreeLibrary(h); ExitThread(code); }
EXPORT BOOL WINAPI IsDebuggerPresent(void) { return FALSE; }
EXPORT BOOL WINAPI GetComputerNameW(LPWSTR out,LPDWORD size) {
    if (!size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    DWORD n=GetEnvironmentVariableW(L"COMPUTERNAME",out,*size);
    if (!n) return FALSE;
    BOOL ok=out && n<*size;
    *size=n;
    if (!ok) SetLastError(ERROR_BUFFER_OVERFLOW);
    return ok;
}
EXPORT BOOL WINAPI IsBadStringPtrW(LPCWSTR s,UINT_PTR count) {
    while (count) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(s,&m,sizeof(m)) || m.State!=MEM_COMMIT ||
            m.Protect&(PAGE_NOACCESS|PAGE_GUARD|PAGE_EXECUTE)) return TRUE;
        SIZE_T n=((ULONG_PTR)m.BaseAddress+m.RegionSize-(ULONG_PTR)s)/sizeof(*s);
        if (!n) return TRUE;
        n=min(n,count); count-=n;
        while (n--) if (!*s++) return FALSE;
    }
    return FALSE;
}
EXPORT BOOL WINAPI IsBadStringPtrA(LPCSTR s,UINT_PTR count) {
    while (count) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(s,&m,sizeof(m)) || m.State!=MEM_COMMIT ||
            m.Protect&(PAGE_NOACCESS|PAGE_GUARD|PAGE_EXECUTE)) return TRUE;
        SIZE_T n=((ULONG_PTR)m.BaseAddress+m.RegionSize-(ULONG_PTR)s);
        if (!n) return TRUE;
        n=min(n,count); count-=n;
        while (n--) if (!*s++) return FALSE;
    }
    return FALSE;
}
EXPORT BOOL WINAPI IsThreadAFiber(void) { return FALSE; }
EXPORT void WINAPI DebugBreak(void) { RaiseException(EXCEPTION_BREAKPOINT,0,0,NULL); }
static UINT error_mode;
EXPORT UINT WINAPI SetErrorMode(UINT mode) { return __atomic_exchange_n(&error_mode,mode,__ATOMIC_ACQ_REL); }
EXPORT UINT WINAPI GetErrorMode(void) { return __atomic_load_n(&error_mode,__ATOMIC_ACQUIRE); }
static ULONG_PTR cookie;
EXPORT PVOID WINAPI EncodePointer(PVOID p) {
    ULONG_PTR key=__atomic_load_n(&cookie,__ATOMIC_ACQUIRE);
    if (!key) {
        ULONG_PTR value=(__rdtsc()^(ULONG_PTR)&cookie)|1;
        if (__atomic_compare_exchange_n(&cookie,&key,value,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) key=value;
    }
    return (PVOID)((ULONG_PTR)p^key);
}
EXPORT PVOID WINAPI DecodePointer(PVOID p) { return EncodePointer(p); }
EXPORT HMODULE WINAPI LoadLibraryA(LPCSTR name) { return module(name,TRUE); }
EXPORT HMODULE WINAPI LoadLibraryW(LPCWSTR name) {
    char s[PATH_CAP]; return narrow(name,s)?module(s,TRUE):NULL;
}
EXPORT HMODULE WINAPI LoadLibraryExA(LPCSTR name,HANDLE file,DWORD flags) {
    if (!file && flags==LOAD_LIBRARY_AS_DATAFILE) {
        if (!module(name,FALSE)) { SetLastError(ERROR_MOD_NOT_FOUND); return NULL; }
        return module(name,TRUE);
    }
    if (file || (flags&~(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS))) {
        SetLastError(ERROR_NOT_SUPPORTED); return NULL;
    }
    if (flags&LOAD_LIBRARY_SEARCH_SYSTEM32) {
        char full[PATH_CAP]="C:\\Windows\\System32\\";
        DWORD n=length(full);
        if (!name || length(name)>=sizeof(full)-n) return NULL;
        for (const char *p=name;*p;p++) if (*p=='/' || *p=='\\' || *p==':') return NULL;
        copy_text(name,full+n,sizeof(full)-n,FALSE);
        return module(full,TRUE);
    }
    return module(name,TRUE);
}
EXPORT HMODULE WINAPI LoadLibraryExW(LPCWSTR name,HANDLE file,DWORD flags) {
    char s[PATH_CAP]; return narrow(name,s)?LoadLibraryExA(s,file,flags):NULL;
}
EXPORT FARPROC WINAPI GetProcAddress(HMODULE h,LPCSTR name) {
    FARPROC fn=(FARPROC)SfModule(2,h,name,0);
    if (!fn) { SetLastError(ERROR_PROC_NOT_FOUND); return NULL; }
    if (!SfAttachModules()) { SetLastError(ERROR_DLL_INIT_FAILED); return NULL; }
    return fn;
}
static DWORD module_name(HMODULE h,void *out,DWORD n,BOOL wide) {
    char name[PATH_CAP]={0};
    if (!SfModule(3,h,name,sizeof(name))) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    if (!n || !out) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    if (copy_text(name,NULL,0,wide)>n) {
        WCHAR text[PATH_CAP];
        copy_text(name,text,PATH_CAP,wide);
        for (DWORD i=0;i<n;i++) {
            if (wide) ((WCHAR *)out)[i]=i+1<n?text[i]:0;
            else ((char *)out)[i]=i+1<n?name[i]:0;
        }
        SetLastError(ERROR_INSUFFICIENT_BUFFER); return n;
    }
    return copy_text(name,out,n,wide);
}
EXPORT DWORD WINAPI GetModuleFileNameA(HMODULE h,LPSTR s,DWORD n) { return module_name(h,s,n,FALSE); }
EXPORT DWORD WINAPI GetModuleFileNameW(HMODULE h,LPWSTR s,DWORD n) { return module_name(h,s,n,TRUE); }
/* SF pins modules and their TLS templates until process detach. */
EXPORT BOOL WINAPI FreeLibrary(HMODULE h) {
    char s[PATH_CAP]; return h && GetModuleFileNameA(h,s,sizeof(s))>0;
}
EXPORT void WINAPI GetStartupInfoW(LPSTARTUPINFOW info) {
    *info=(STARTUPINFOW){.cb=sizeof(*info),.dwFlags=STARTF_USESTDHANDLES,
        .hStdInput=GetStdHandle(STD_INPUT_HANDLE),.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE),
        .hStdError=GetStdHandle(STD_ERROR_HANDLE)};
}
EXPORT void WINAPI GetSystemInfo(LPSYSTEM_INFO info) {
    *info=(SYSTEM_INFO){.wProcessorArchitecture=PROCESSOR_ARCHITECTURE_AMD64,.dwPageSize=4096,
        .lpMinimumApplicationAddress=(void *)0x200000,.lpMaximumApplicationAddress=(void *)0x7fffffffffff,
        .dwActiveProcessorMask=1,.dwNumberOfProcessors=1,.dwProcessorType=PROCESSOR_AMD_X8664,
        .dwAllocationGranularity=65536,.wProcessorLevel=6};
}
EXPORT void WINAPI GetNativeSystemInfo(LPSYSTEM_INFO info) { GetSystemInfo(info); }
EXPORT HRESULT WINAPI GetMachineTypeAttributes(USHORT machine,MACHINE_ATTRIBUTES *attr) {
    if (!attr) return E_INVALIDARG;
    *attr=machine==IMAGE_FILE_MACHINE_AMD64 || machine==IMAGE_FILE_MACHINE_I386?UserEnabled:0;
    return S_OK;
}
IMPORT LONG NtQueryInformationProcess(HANDLE,DWORD,void *,DWORD,DWORD *);
EXPORT BOOL WINAPI IsWow64Process2(HANDLE process,USHORT *machine,USHORT *native) {
    ULONG_PTR address;
    if (!machine || !success(NtQueryInformationProcess(process,26,&address,sizeof(address),NULL))) return FALSE;
    *machine=address?IMAGE_FILE_MACHINE_I386:IMAGE_FILE_MACHINE_UNKNOWN;
    if (native) *native=IMAGE_FILE_MACHINE_AMD64;
    return TRUE;
}
EXPORT BOOL WINAPI IsWow64Process(HANDLE process,PBOOL result) {
    USHORT machine;
    if (!result || !IsWow64Process2(process,&machine,NULL)) return FALSE;
    *result=machine!=IMAGE_FILE_MACHINE_UNKNOWN; return TRUE;
}
/* This DLL runs only in the native 64-bit view. There is no redirector. */
EXPORT BOOL WINAPI Wow64DisableWow64FsRedirection(PVOID *previous) {
    if (!previous) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *previous=NULL;
    return TRUE;
}
EXPORT BOOL WINAPI Wow64RevertWow64FsRedirection(PVOID previous) {
    if (previous) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return TRUE;
}
EXPORT HANDLE WINAPI GetCurrentThread(void) { return (HANDLE)-2; }
EXPORT DWORD WINAPI GetCurrentProcessorNumber(void) { return 0; }
EXPORT BOOL WINAPI GetProcessAffinityMask(HANDLE h,PDWORD_PTR process,PDWORD_PTR system) {
    if (!process || !system || !GetProcessId(h)) return FALSE;
    *process=*system=1; return TRUE;
}
EXPORT BOOL WINAPI SetProcessAffinityMask(HANDLE h,DWORD_PTR mask) {
    if (mask!=1) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (GetProcessId(h)!=GetCurrentProcessId()) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    return TRUE;
}
EXPORT BOOL WINAPI GetProcessTimes(HANDLE h,LPFILETIME start,LPFILETIME end,LPFILETIME sys,LPFILETIME user) {
    FILETIME data[4];
    if (!start || !end || !sys || !user || !success(SfProcessTimes(h,data))) return FALSE;
    *start=data[0]; *end=data[1]; *sys=data[2]; *user=data[3]; return TRUE;
}
EXPORT BOOL WINAPI GetThreadContext(HANDLE h,LPCONTEXT ctx) { return success(NtGetContextThread(h,ctx)); }
EXPORT BOOL WINAPI SetThreadContext(HANDLE h,const CONTEXT *ctx) { return success(NtSetContextThread(h,ctx)); }
EXPORT DWORD WINAPI SuspendThread(HANDLE h) {
    DWORD n; return success(NtSuspendThread(h,&n))?n:MAXDWORD;
}
EXPORT DWORD WINAPI ResumeThread(HANDLE h) {
    DWORD n; return success(NtResumeThread(h,&n))?n:MAXDWORD;
}
EXPORT BOOL WINAPI GetExitCodeThread(HANDLE h,LPDWORD code) {
    ULONG_PTR info[6];
    if (!code) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (h==GetCurrentThread()) { *code=STILL_ACTIVE; return TRUE; }
    if (!success(NtQueryInformationThread(h,0,info,sizeof(info),NULL))) return FALSE;
    *code=info[0]; return TRUE;
}
EXPORT DWORD WINAPI GetThreadId(HANDLE h) {
    ULONG_PTR info[6];
    if (h==GetCurrentThread()) return GetCurrentThreadId();
    return success(NtQueryInformationThread(h,0,info,sizeof(info),NULL))?info[3]:0;
}
EXPORT int WINAPI GetThreadPriority(HANDLE h) {
    ULONG_PTR info[6];
    if (h!=GetCurrentThread() && !success(NtQueryInformationThread(h,0,info,sizeof(info),NULL)))
        return THREAD_PRIORITY_ERROR_RETURN;
    return THREAD_PRIORITY_NORMAL;
}
EXPORT BOOL WINAPI SetThreadPriority(HANDLE h,int priority) {
    if (priority!=THREAD_PRIORITY_NORMAL) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return GetThreadPriority(h)==THREAD_PRIORITY_NORMAL;
}
EXPORT BOOL WINAPI IsProcessorFeaturePresent(DWORD feature) {
    unsigned a,b,c,d;
    if (!__get_cpuid(1,&a,&b,&c,&d)) return FALSE;
    switch (feature) {
    case PF_COMPARE_EXCHANGE_DOUBLE: case PF_MMX_INSTRUCTIONS_AVAILABLE:
    case PF_XMMI_INSTRUCTIONS_AVAILABLE: case PF_RDTSC_INSTRUCTION_AVAILABLE:
    case PF_PAE_ENABLED: case PF_XMMI64_INSTRUCTIONS_AVAILABLE: case PF_NX_ENABLED: return TRUE;
    case PF_SSE3_INSTRUCTIONS_AVAILABLE: return !!(c&bit_SSE3);
    case PF_SSSE3_INSTRUCTIONS_AVAILABLE: return !!(c&bit_SSSE3);
    case PF_SSE4_1_INSTRUCTIONS_AVAILABLE: return !!(c&bit_SSE4_1);
    case PF_SSE4_2_INSTRUCTIONS_AVAILABLE: return !!(c&bit_SSE4_2);
    case PF_COMPARE_EXCHANGE128: return !!(c&bit_CMPXCHG16B);
    case PF_RDRAND_INSTRUCTION_AVAILABLE: return !!(c&bit_RDRND);
    default: return FALSE;
    }
}
EXPORT DWORD WINAPI GetTimeZoneInformation(LPTIME_ZONE_INFORMATION info) {
    if (!info) { SetLastError(ERROR_INVALID_PARAMETER); return TIME_ZONE_ID_INVALID; }
    *info=(TIME_ZONE_INFORMATION){.StandardName=L"UTC",.DaylightName=L"UTC"};
    return TIME_ZONE_ID_UNKNOWN;
}
EXPORT BOOL WINAPI SetPriorityClass(HANDLE h,DWORD cls) {
    if (h!=GetCurrentProcess() || cls!=NORMAL_PRIORITY_CLASS) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return TRUE;
}
IMPORT LONG NtTerminateProcess(HANDLE,UINT);
EXPORT BOOL WINAPI TerminateProcess(HANDLE h,UINT status) {
    if (!h) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    return success(NtTerminateProcess(h,status));
}
EXPORT BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *v) { return success(NtQueryPerformanceCounter(v,NULL)); }
EXPORT BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *v) {
    LARGE_INTEGER now; return success(NtQueryPerformanceCounter(&now,v));
}
EXPORT ULONGLONG WINAPI GetTickCount64(void) {
    LARGE_INTEGER time,freq;
    if (NtQueryPerformanceCounter(&time,&freq)) return 0;
    return time.QuadPart*1000/freq.QuadPart;
}
EXPORT DWORD WINAPI GetTickCount(void) { return GetTickCount64(); }
EXPORT void WINAPI GetSystemTimeAsFileTime(FILETIME *time) { NtQuerySystemTime(time); }
EXPORT void WINAPI GetSystemTimePreciseAsFileTime(FILETIME *time) { NtQuerySystemTime(time); }
EXPORT LONG WINAPI CompareFileTime(const FILETIME *a,const FILETIME *b) {
    if (a->dwHighDateTime!=b->dwHighDateTime) return a->dwHighDateTime>b->dwHighDateTime?1:-1;
    return (a->dwLowDateTime>b->dwLowDateTime)-(a->dwLowDateTime<b->dwLowDateTime);
}
static PHANDLER_ROUTINE ctrl[16];
static BOOL ignore_ctrl;
static BOOL change_console(DWORD pid,ULONG_PTR op) {
    if (!success(SfConsole((HANDLE)(ULONG_PTR)pid,op,standard_handles()))) return FALSE;
    for (unsigned i=0;i<16;i++) ctrl[i]=NULL;
    ignore_ctrl=FALSE;
    return TRUE;
}
EXPORT BOOL WINAPI AttachConsole(DWORD pid) { return change_console(pid,SF_CONSOLE_ATTACH); }
EXPORT BOOL WINAPI FreeConsole(void) { return change_console(0,SF_CONSOLE_FREE); }
EXPORT DWORD WINAPI GetConsoleProcessList(LPDWORD list,DWORD count) {
    return success(SfConsole(list,SF_CONSOLE_PROCESSES,&count))?count:0;
}
static DWORD WINAPI control_event(void *arg) {
    DWORD event=(ULONG_PTR)arg;
    if (!event && ignore_ctrl) return 0;
    for (int i=15;i>=0;i--) if (ctrl[i] && ctrl[i](event)) return 0;
    ExitProcess(0xc000013a);
}
EXPORT BOOL WINAPI SetConsoleCtrlHandler(PHANDLER_ROUTINE fn,BOOL add) {
    if (!success(SfConsole(NULL,SF_CONSOLE_HANDLER,control_event))) return FALSE;
    if (!fn) { ignore_ctrl=add; return TRUE; }
    for (unsigned i=0;i<16;i++) if (ctrl[i]==(add?NULL:fn)) {
        ctrl[i]=add?fn:NULL; return TRUE;
    }
    SetLastError(add?ERROR_NOT_ENOUGH_MEMORY:ERROR_INVALID_PARAMETER); return FALSE;
}
EXPORT BOOL WINAPI GetConsoleMode(HANDLE h,LPDWORD mode) {
    if (!mode) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return success(SfConsole(h,SF_CONSOLE_GET_MODE,mode));
}
EXPORT BOOL WINAPI SetConsoleMode(HANDLE h,DWORD mode) {
    return success(SfConsole(h,SF_CONSOLE_SET_MODE,&mode));
}
EXPORT BOOL WINAPI FlushConsoleInputBuffer(HANDLE h) {
    return success(SfConsole(h,SF_CONSOLE_FLUSH,NULL));
}
EXPORT BOOL WINAPI WriteConsoleA(HANDLE h,const void *s,DWORD n,LPDWORD done,LPVOID reserved) {
    if (done) *done=0;
    if (reserved || (!s && n)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!success(SfConsole(h,SF_CONSOLE_CHECK_OUTPUT,NULL))) return FALSE;
    /* A PTY can accept only part of a write while Terminal drains the queue. */
    DWORD pos=0;
    while (pos<n) {
        DWORD used;
        if (!WriteFile(h,(const char *)s+pos,n-pos,&used,NULL) || !used) return FALSE;
        pos+=used;
        if (done) *done=pos;
    }
    return TRUE;
}
EXPORT BOOL WINAPI WriteConsoleW(HANDLE h,const void *s,DWORD n,LPDWORD done,LPVOID reserved) {
    const WCHAR *str=s;
    DWORD pos=0;
    if (done) *done=0;
    if (reserved || (!s && n)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!n) return success(SfConsole(h,SF_CONSOLE_CHECK_OUTPUT,NULL));
    while (pos<n) {
        char utf8[768]; DWORD used;
        DWORD take=n-pos>192?192:n-pos;
        if (pos+take<n && (str[pos+take-1]&0xfc00)==0xd800) take--;
        DWORD bytes=WideCharToMultiByte(CP_UTF8,0,str+pos,take,utf8,sizeof(utf8),NULL,NULL);
        if (!bytes || !WriteConsoleA(h,utf8,bytes,&used,reserved) || used!=bytes) return FALSE;
        pos+=take;
        if (done) *done=pos;
    }
    return TRUE;
}
EXPORT UINT WINAPI GetConsoleCP(void) { return CP_UTF8; }
EXPORT UINT WINAPI GetConsoleOutputCP(void) { return CP_UTF8; }
EXPORT UINT WINAPI GetACP(void) { return 1252; }
EXPORT UINT WINAPI GetOEMCP(void) { return 437; }
EXPORT BOOL WINAPI IsValidCodePage(UINT cp) { return cp==437 || cp==1252 || cp==CP_UTF8; }
EXPORT BOOL WINAPI GetCPInfo(UINT cp,LPCPINFO info) {
    if (cp==CP_OEMCP) cp=GetOEMCP();
    if (cp==CP_ACP || cp==CP_THREAD_ACP) cp=GetACP();
    if (!info || !IsValidCodePage(cp)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *info=(CPINFO){.MaxCharSize=cp==CP_UTF8?4:1,.DefaultChar={'?',0}}; return TRUE;
}
EXPORT void WINAPI OutputDebugStringA(LPCSTR s) {
    DWORD done; if (s) WriteFile(GetStdHandle(STD_ERROR_HANDLE),s,length(s),&done,NULL);
}
EXPORT void WINAPI OutputDebugStringW(LPCWSTR s) {
    if (!s) return;
    int n=WideCharToMultiByte(CP_UTF8,0,s,-1,NULL,0,NULL,NULL);
    char *buf=HeapAlloc(GetProcessHeap(),0,n);
    if (buf && WideCharToMultiByte(CP_UTF8,0,s,-1,buf,n,NULL,NULL)) OutputDebugStringA(buf);
    HeapFree(GetProcessHeap(),0,buf);
}
EXPORT BOOL WINAPI ReadConsoleA(HANDLE h,LPVOID data,DWORD len,LPDWORD read,PCONSOLE_READCONSOLE_CONTROL control) {
    if (!data || !read || control) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *read=0;
    return success(SfConsole(h,SF_CONSOLE_CHECK_INPUT,NULL)) && ReadFile(h,data,len,read,NULL);
}
EXPORT BOOL WINAPI ReadConsoleW(HANDLE h,LPVOID data,DWORD len,LPDWORD read,PCONSOLE_READCONSOLE_CONTROL control) {
    DWORD mode,n=0;
    if (!data || !read || (control && (control->nLength!=sizeof(*control) || control->nInitialChars>len))) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    *read=0;
    if (!success(SfConsole(h,SF_CONSOLE_CHECK_INPUT,NULL)) || !GetConsoleMode(h,&mode)) return FALSE;
    if (control) { n=control->nInitialChars; control->dwControlKeyState=0; }
    while (n<len) {
        char buf[4]; DWORD used;
        if (!ReadFile(h,buf,1,&used,NULL)) return FALSE;
        if (!used) break;
        BYTE c=buf[0]; unsigned bytes=c<194 || c>244?1:c<224?2:c<240?3:4;
        for (unsigned i=1;i<bytes;i++) if (!ReadFile(h,buf+i,1,&used,NULL) || !used) return FALSE;
        int units=MultiByteToWideChar(CP_UTF8,0,buf,bytes,(WCHAR *)data+n,len-n);
        if (!units) return FALSE;
        n+=units;
        if (c=='\n' || !(mode&ENABLE_LINE_INPUT) || (control && c<32 && (control->dwCtrlWakeupMask&(1u<<c)))) break;
    }
    *read=n; return TRUE;
}
EXPORT BOOL WINAPI GetConsoleScreenBufferInfo(HANDLE h,PCONSOLE_SCREEN_BUFFER_INFO info) {
    USHORT size[4];
    if (!info) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!success(SfConsole(h,SF_CONSOLE_SIZE,size))) return FALSE;
    *info=(CONSOLE_SCREEN_BUFFER_INFO){.dwSize={size[1],size[0]},.wAttributes=7,
        .srWindow={0,0,size[1]-1,size[0]-1},.dwMaximumWindowSize={size[1],size[0]}};
    return TRUE;
}
static char *decimal(char *out,unsigned n) {
    char digits[12]; unsigned count=0;
    do { digits[count++]='0'+n%10; n/=10; } while (n);
    while (count) *out++=digits[--count];
    return out;
}
static BOOL console_sequence(HANDLE h,const char *s,DWORD n) {
    DWORD done=0;
    return WriteConsoleA(h,s,n,&done,NULL) && done==n;
}
EXPORT BOOL WINAPI VerifyConsoleIoHandle(HANDLE h) {
    DWORD mode;
    return GetConsoleMode(h,&mode);
}
EXPORT BOOL WINAPI GetNumberOfConsoleInputEvents(HANDLE h,LPDWORD count) {
    if (!count) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    DWORD bytes=0;
    if (!success(SfConsole(h,SF_CONSOLE_PENDING,&bytes))) return FALSE;
    *count=bytes;
    return TRUE;
}
EXPORT BOOL WINAPI ReadConsoleInputA(HANDLE h,PINPUT_RECORD records,DWORD count,LPDWORD read) {
    if (!records || !read) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *read=0;
    if (!success(SfConsole(h,SF_CONSOLE_CHECK_INPUT,NULL))) return FALSE;
    while (*read<count) {
        BYTE c; DWORD n=0;
        if (!ReadFile(h,&c,1,&n,NULL)) return *read!=0;
        if (!n) break;
        records[*read]=(INPUT_RECORD){.EventType=KEY_EVENT,
            .Event.KeyEvent={.bKeyDown=TRUE,.wRepeatCount=1,.uChar.AsciiChar=(CHAR)c}};
        ++*read;
    }
    return TRUE;
}
EXPORT BOOL WINAPI SetConsoleCursorPosition(HANDLE h,COORD pos) {
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!GetConsoleScreenBufferInfo(h,&info)) return FALSE;
    if (pos.X<0 || pos.Y<0 || pos.X>=info.dwSize.X || pos.Y>=info.dwSize.Y) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    char sequence[32],*p=sequence;
    *p++=27; *p++='['; p=decimal(p,(unsigned)pos.Y+1); *p++=';';
    p=decimal(p,(unsigned)pos.X+1); *p++='H';
    return console_sequence(h,sequence,p-sequence);
}
EXPORT BOOL WINAPI GetConsoleCursorInfo(HANDLE h,PCONSOLE_CURSOR_INFO info) {
    if (!info || !GetConsoleScreenBufferInfo(h,&(CONSOLE_SCREEN_BUFFER_INFO){0})) {
        if (!info) SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *info=(CONSOLE_CURSOR_INFO){25,TRUE};
    return TRUE;
}
EXPORT BOOL WINAPI SetConsoleCursorInfo(HANDLE h,const CONSOLE_CURSOR_INFO *info) {
    if (!info || !info->dwSize || info->dwSize>100 || !GetConsoleScreenBufferInfo(h,&(CONSOLE_SCREEN_BUFFER_INFO){0})) {
        if (info && (info->dwSize==0 || info->dwSize>100)) SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    static const char hide[]={27,'[','?','2','5','l'},show[]={27,'[','?','2','5','h'};
    return console_sequence(h,info->bVisible?show:hide,sizeof(hide));
}
EXPORT BOOL WINAPI FillConsoleOutputCharacterW(HANDLE h,WCHAR value,DWORD count,COORD pos,LPDWORD written) {
    if (written) *written=0;
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!written || !GetConsoleScreenBufferInfo(h,&info)) return FALSE;
    if (pos.X<0 || pos.Y<0 || pos.X>=info.dwSize.X || pos.Y>=info.dwSize.Y) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    DWORD total=(DWORD)(info.dwSize.X-pos.X)+(DWORD)(info.dwSize.Y-pos.Y-1)*info.dwSize.X;
    if (count>total) count=total;
    if (!SetConsoleCursorPosition(h,pos)) return FALSE;
    WCHAR buffer[128];
    for (unsigned i=0;i<sizeof(buffer)/sizeof(*buffer);i++) buffer[i]=value;
    while (*written<count) {
        DWORD n=count-*written,done=0;
        if (n>sizeof(buffer)/sizeof(*buffer)) n=sizeof(buffer)/sizeof(*buffer);
        if (!WriteConsoleW(h,buffer,n,&done,NULL)) return FALSE;
        *written+=done;
        if (done<n) return FALSE;
    }
    SetConsoleCursorPosition(h,info.dwCursorPosition);
    return TRUE;
}
EXPORT BOOL WINAPI FillConsoleOutputAttribute(HANDLE h,WORD attributes,DWORD count,COORD pos,LPDWORD written) {
    (void)attributes;
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!written || !GetConsoleScreenBufferInfo(h,&info)) return FALSE;
    if (pos.X<0 || pos.Y<0 || pos.X>=info.dwSize.X || pos.Y>=info.dwSize.Y) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    DWORD total=(DWORD)(info.dwSize.X-pos.X)+(DWORD)(info.dwSize.Y-pos.Y-1)*info.dwSize.X;
    *written=count<total?count:total;
    return TRUE;
}
EXPORT BOOL WINAPI SetConsoleTextAttribute(HANDLE h,WORD attributes) {
    if (!success(SfConsole(h,SF_CONSOLE_CHECK_OUTPUT,NULL))) return FALSE;
    unsigned fg=attributes&15,bg=(attributes>>4)&15;
    char sequence[32],*p=sequence;
    *p++=27; *p++='['; p=decimal(p,fg<8?30+fg:90+fg-8); *p++=';';
    p=decimal(p,bg<8?40+bg:100+bg-8); *p++='m';
    return console_sequence(h,sequence,p-sequence);
}
EXPORT BOOL WINAPI SetConsoleTitleW(LPCWSTR title) {
    if (!title) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    int n=WideCharToMultiByte(CP_UTF8,0,title,-1,NULL,0,NULL,NULL);
    if (!n || n>4096) return FALSE;
    char *text=HeapAlloc(GetProcessHeap(),0,n);
    if (!text) return FALSE;
    BOOL ok=WideCharToMultiByte(CP_UTF8,0,title,-1,text,n,NULL,NULL)>0;
    if (ok) {
        HANDLE h=GetStdHandle(STD_OUTPUT_HANDLE);
        static const char prefix[]={27,']','0',';'},suffix=7;
        DWORD done;
        DWORD text_len=(DWORD)n-1;
        ok=WriteFile(h,prefix,sizeof(prefix),&done,NULL) && done==sizeof(prefix) &&
           WriteFile(h,text,text_len,&done,NULL) && done==text_len && WriteFile(h,&suffix,1,&done,NULL) && done==1;
    }
    HeapFree(GetProcessHeap(),0,text);
    return ok;
}
static LPTOP_LEVEL_EXCEPTION_FILTER filter;
static PVECTORED_EXCEPTION_HANDLER handlers[16];
EXPORT PVOID WINAPI AddVectoredExceptionHandler(ULONG first,PVECTORED_EXCEPTION_HANDLER handler) {
    if (!handler) return NULL;
    for (int i=0;i<16;i++) {
        int slot=first?7-i:8+i;
        if (slot<0 || slot>=16) break;
        PVECTORED_EXCEPTION_HANDLER empty=NULL;
        if (__atomic_compare_exchange_n(&handlers[slot],&empty,handler,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED))
            return &handlers[slot];
    }
    return NULL;
}
EXPORT ULONG WINAPI RemoveVectoredExceptionHandler(PVOID handle) {
    for (unsigned i=0;i<16;i++) if (handle==&handlers[i]) return __atomic_exchange_n(&handlers[i],NULL,__ATOMIC_ACQ_REL)!=NULL;
    return 0;
}
EXPORT LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER fn) {
    return __atomic_exchange_n(&filter,fn,__ATOMIC_ACQ_REL);
}
EXPORT LONG WINAPI UnhandledExceptionFilter(EXCEPTION_POINTERS *p) {
    LPTOP_LEVEL_EXCEPTION_FILTER fn=__atomic_load_n(&filter,__ATOMIC_ACQUIRE);
    return fn && fn!=UnhandledExceptionFilter?fn(p):EXCEPTION_CONTINUE_SEARCH;
}
EXPORT void WINAPI RaiseException(DWORD code,DWORD flags,DWORD n,const ULONG_PTR *args) {
    CONTEXT context={0}; RtlCaptureContext(&context);
    EXCEPTION_RECORD record={.ExceptionCode=code,.ExceptionFlags=flags&EXCEPTION_NONCONTINUABLE,
        .ExceptionAddress=__builtin_return_address(0)};
    if (args) {
        record.NumberParameters=n>EXCEPTION_MAXIMUM_PARAMETERS?EXCEPTION_MAXIMUM_PARAMETERS:n;
        for (DWORD i=0;i<record.NumberParameters;i++) record.ExceptionInformation[i]=args[i];
    }
    EXCEPTION_POINTERS info={&record,&context};
    for (unsigned i=0;i<16;i++) {
        PVECTORED_EXCEPTION_HANDLER fn=__atomic_load_n(&handlers[i],__ATOMIC_ACQUIRE);
        if (fn && fn(&info)==EXCEPTION_CONTINUE_EXECUTION && !record.ExceptionFlags) return;
    }
    if (UnhandledExceptionFilter(&info)!=EXCEPTION_CONTINUE_EXECUTION || record.ExceptionFlags) ExitProcess(code);
}
