#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { puts("FAIL win10 " #x); ExitProcess(1); } } while (0)
static HANDLE ready;
static DWORD tls,fls;
static volatile LONG cleanups;
static volatile LONG state;
static int (*plugin)(void);
static void WINAPI cleanup(void *arg) { if (arg==&state) InterlockedIncrement(&cleanups); }

static DWORD WINAPI worker(void *arg) {
    CHECK(TlsGetValue(tls)==NULL && TlsSetValue(tls,arg) && TlsGetValue(tls)==arg);
    CHECK(!FlsGetValue(fls) && FlsSetValue(fls,(void *)&state));
    CHECK(plugin()==2102);
    InterlockedExchange(&state,1);
    WakeByAddressSingle((void *)&state);
    CHECK(SetEvent(ready));
    return 0x12345678;
}
static void threads(void) {
    CHECK(!LoadLibraryA("missing.dll") && GetLastError()==ERROR_MOD_NOT_FOUND);
    HMODULE module=LoadLibraryA("PLUGIN");
    CHECK(module && GetModuleHandleW(L"plugin.dll")==module);
    plugin=(void *)GetProcAddress(module,MAKEINTRESOURCEA(7));
    CHECK(plugin && plugin()==1101);
    tls=TlsAlloc();
    fls=FlsAlloc(cleanup);
    CHECK(fls!=FLS_OUT_OF_INDEXES && FlsSetValue(fls,module));
    CHECK(tls!=TLS_OUT_OF_INDEXES && TlsSetValue(tls,module));
    ready=CreateEventW(NULL,FALSE,FALSE,NULL);
    DWORD tid,code;
    HANDLE thread=CreateThread(NULL,0,worker,&tid,CREATE_SUSPENDED,&tid);
    CHECK(thread && ready && tid==GetThreadId(thread) && GetExitCodeThread(thread,&code) && code==STILL_ACTIVE);
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS|TH32CS_SNAPTHREAD,0);
    CHECK(snapshot!=INVALID_HANDLE_VALUE);
    CONTEXT c={.ContextFlags=CONTEXT_FULL};
    CHECK(GetThreadContext(thread,&c) && c.Rip && c.Rsp && SetThreadContext(thread,&c));
    CHECK(SuspendThread(thread)==1 && ResumeThread(thread)==2 && WaitForSingleObject(thread,0)==WAIT_TIMEOUT);
    CHECK(ResumeThread(thread)==1);
    LONG zero=0;
    CHECK(WaitOnAddress(&state,&zero,sizeof(state),3000) && state==1);
    HANDLE both[]={ready,thread};
    CHECK(WaitForMultipleObjects(2,both,TRUE,3000)==WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(thread,&code) && code==0x12345678 && WaitForSingleObject(ready,0)==WAIT_TIMEOUT);
    /* The worker exited before either cursor was read. */
    PROCESSENTRY32W p={.dwSize=sizeof(p)};
    THREADENTRY32 t={.dwSize=sizeof(t)};
    CHECK(Process32FirstW(snapshot,&p) && Thread32First(snapshot,&t));
    unsigned matches=0,threads=0;
    do {
        if (p.th32ProcessID==GetCurrentProcessId()) {
            CHECK(p.cntThreads==2 && !wcscmp(p.szExeFile,L"win10.exe"));
            matches++;
        }
    } while (Process32NextW(snapshot,&p));
    CHECK(matches==1 && GetLastError()==ERROR_NO_MORE_FILES);
    do {
        if (t.th32OwnerProcessID==GetCurrentProcessId()) {
            CHECK(t.th32ThreadID==tid || t.th32ThreadID==GetCurrentThreadId());
            threads++;
        }
    } while (Thread32Next(snapshot,&t));
    CHECK(threads==2 && GetLastError()==ERROR_NO_MORE_FILES);
    CHECK(Process32FirstW(snapshot,&p) && CloseHandle(snapshot));
    puts("[pass] stable Toolhelp process and thread snapshots");
    CHECK(plugin()==3101 && TlsGetValue(tls)==module && TlsFree(tls));
    CHECK(cleanups==1 && FlsGetValue(fls)==module && FlsFree(fls));
    CHECK(CloseHandle(thread) && CloseHandle(ready) && FreeLibrary(module));
    HANDLE sem=CreateSemaphoreW(NULL,0,2,NULL),copy;
    HANDLE me=GetCurrentProcess();
    CHECK(sem && DuplicateHandle(me,sem,me,&copy,0,FALSE,DUPLICATE_SAME_ACCESS));
    CHECK(ReleaseSemaphore(sem,1,NULL) && CloseHandle(sem) && !WaitForSingleObject(copy,0) && CloseHandle(copy));
    HANDLE port=CreateIoCompletionPort(INVALID_HANDLE_VALUE,NULL,0,1);
    OVERLAPPED packet={0},*result;
    ULONG_PTR key;
    CHECK(port && PostQueuedCompletionStatus(port,42,11,&packet));
    CHECK(GetQueuedCompletionStatus(port,&code,&key,&result,0) && code==42 && key==11 && result==&packet);
    CHECK(!GetQueuedCompletionStatus(port,&code,&key,&result,0) && GetLastError()==WAIT_TIMEOUT && !result);
    CHECK(CloseHandle(port));
    puts("[pass] LoadLibrary, TLS, thread context, WaitOnAddress, events, IOCP");
}
static void folders(void) {
    char path[MAX_PATH];
    CHECK(GetWindowsDirectoryA(path,sizeof(path)) && !strcmp(path,"C:\\Windows"));
    CHECK(GetSystemDirectoryA(path,sizeof(path)) && !strcmp(path,"C:\\Windows\\System32"));
    CHECK(GetModuleFileNameA(GetModuleHandleA("kernel32"),path,sizeof(path)) &&
          !_stricmp(path,"C:\\Windows\\System32\\kernel32.dll"));
    CHECK(GetEnvironmentVariableA("SystemRoot",path,sizeof(path)) && !strcmp(path,"C:\\Windows"));
    CHECK(GetEnvironmentVariableA("ProgramFiles",path,sizeof(path)) && !strcmp(path,"C:\\Program Files"));
    CHECK(GetFileAttributesA(path)!=INVALID_FILE_ATTRIBUTES);
    CHECK(GetFileAttributesA("C:/Windows/System32/drivers")!=INVALID_FILE_ATTRIBUTES);
    CHECK(GetFileAttributesA("C:/Users/root/AppData/Roaming")!=INVALID_FILE_ATTRIBUTES);
    CHECK(GetFullPathNameA("C:/Users/root/../Public",sizeof(path),path,NULL) && !strcmp(path,"C:\\Users\\Public"));
    CHECK(GetFullPathNameA("C:/../../Windows/System32",sizeof(path),path,NULL) && !strcmp(path,"C:\\Windows\\System32"));
    CHECK(GetTempPathA(sizeof(path),path) && !strcmp(path,"C:\\Users\\root\\AppData\\Local\\Temp\\"));
    CHECK(SetEnvironmentVariableA("TMP","Z:/tmp") && GetTempPathA(sizeof(path),path) && !strcmp(path,"Z:\\tmp\\"));
    CHECK(CopyFileA("C:/Windows/System32/kernel32.dll","C:/Users/root/Documents/kernel32.copy",FALSE));
    CHECK(DeleteFileA("Z:/root/Documents/kernel32.copy"));
    puts("[pass] Windows directories, System32, profile junction and TEMP override");
}
static void files(void) {
    const char text[]="Việt Nam 🌏\n";
    const WCHAR path[]=L"C:/Thử 🌏.txt";
    HANDLE f=CreateFileW(path,GENERIC_WRITE|GENERIC_READ,FILE_SHARE_READ,NULL,CREATE_ALWAYS,0,NULL);
    DWORD n;
    CHECK(f!=INVALID_HANDLE_VALUE && WriteFile(f,text,sizeof(text)-1,&n,NULL) && n==sizeof(text)-1);
    CHECK(FlushFileBuffers(f));
    HANDLE second=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    OVERLAPPED lock={.Offset=1024};
    CHECK(second!=INVALID_HANDLE_VALUE && LockFileEx(f,LOCKFILE_EXCLUSIVE_LOCK,0,5,0,&lock));
    CHECK(!LockFileEx(second,LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&lock) && GetLastError()==ERROR_LOCK_VIOLATION);
    CHECK(UnlockFileEx(f,0,5,0,&lock) && LockFileEx(second,LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&lock));
    OVERLAPPED at={.Offset=sizeof(text)-2,.hEvent=CreateEventW(NULL,FALSE,FALSE,NULL)};
    char ch;
    CHECK(at.hEvent && ReadFile(second,&ch,1,NULL,&at) && ch=='\n' && !WaitForSingleObject(at.hEvent,0));
    CHECK(GetOverlappedResult(second,&at,&n,FALSE) && n==1 && CloseHandle(second) && CloseHandle(at.hEvent));
    STORAGE_DEVICE_NUMBER disk;
    CHECK(DeviceIoControl(f,IOCTL_STORAGE_GET_DEVICE_NUMBER,NULL,0,&disk,sizeof(disk),&n,NULL));
    CHECK(n==sizeof(disk) && disk.DeviceType==FILE_DEVICE_DISK);
    HANDLE section=CreateFileMappingW(f,NULL,PAGE_READONLY,0,0,NULL);
    CHECK(section && CloseHandle(f));
    CHECK(!MapViewOfFile(section,FILE_MAP_WRITE,0,0,0) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!MapViewOfFile(section,FILE_MAP_READ,0,0,sizeof(text)));
    const char *view=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    DWORD previous;
    CHECK(view && !VirtualProtect((void *)view,1,PAGE_READWRITE,&previous));
    CHECK(view && CloseHandle(section) && !memcmp(view,text,sizeof(text)-1) && FlushViewOfFile(view,0) && UnmapViewOfFile(view));
    CHECK(CopyFileW(L"c:/thử 🌏.TXT",L"Z:/ROOT/Win10.txt",FALSE));
    WIN32_FIND_DATAA found;
    HANDLE search=FindFirstFileA("C:/SYSTEM32/*.DLL",&found);
    CHECK(search!=INVALID_HANDLE_VALUE);
    BOOL seen=FALSE;
    do { if (!_stricmp(found.cFileName,"kernel32.dll")) seen=TRUE; } while (FindNextFileA(search,&found));
    CHECK(seen && GetLastError()==ERROR_NO_MORE_FILES && FindClose(search));
    puts("[pass] UTF-16 file, C:/, Z:/root, section, storage IOCTL, System32");
}
int main(int argc,char **argv) {
    USHORT machine,native;
    CHECK(IsWow64Process2(GetCurrentProcess(),&machine,&native) && !machine && native==IMAGE_FILE_MACHINE_AMD64);
    FILETIME now,start,end,sys,user;
    CHECK(GetProcessTimes(GetCurrentProcess(),&start,&end,&sys,&user));
    GetSystemTimePreciseAsFileTime(&now);
    CHECK(CompareFileTime(&now,&start)>=0);
    if (argc>1 && !strcmp(argv[1],"--stdio")) {
        DWORD n;
        CHECK(WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),"out\0\r\n",6,&n,NULL) && n==6);
        CHECK(WriteFile(GetStdHandle(STD_ERROR_HANDLE),"error\n",6,&n,NULL) && n==6);
        return 37;
    }
    if (argc>1 && !strcmp(argv[1],"--exit")) return 37;
    if (argc>1 && !strcmp(argv[1],"--child")) {
        char s[100]; DWORD n;
        CHECK(argc==3 && !strcmp(argv[2],"42 🌏"));
        CHECK(GetEnvironmentVariableA("sf_parent",s,sizeof(s)) && !strcmp(s,"child value"));
        CHECK(GetCurrentDirectoryA(sizeof(s),s) && !strcmp(s,"Z:\\root"));
        HANDLE in=GetStdHandle(STD_INPUT_HANDLE),err=GetStdHandle(STD_ERROR_HANDLE);
        OVERLAPPED start_at={0};
        CHECK(ReadFile(in,s,7,&n,&start_at) && n==7 && !memcmp(s,"before!",7));
        CHECK(!WriteFile(in,"X",1,&n,NULL) && GetLastError()==ERROR_ACCESS_DENIED);
        CHECK(!SetEndOfFile(in) && GetLastError()==ERROR_ACCESS_DENIED);
        CHECK(!SetFileTime(in,NULL,NULL,&now) && GetLastError()==ERROR_ACCESS_DENIED);
        CHECK(!ReadFile(err,s,1,&n,&start_at) && GetLastError()==ERROR_ACCESS_DENIED);
        CHECK(WriteFile(err,"!",1,&n,&start_at) && n==1);
        CHECK(!DeleteFileW(L"C:/Shared.bin") && GetLastError()==ERROR_SHARING_VIOLATION);
        CHECK(GetEnvironmentVariableA("SF_HANDLES",s,sizeof(s)) && strchr(s,' '));
        char *sep=strchr(s,' '); *sep++=0;
        char *last=strchr(sep,' '); CHECK(last); *last++=0;
        char *data=strchr(last,' '); CHECK(data); *data++=0;
        HANDLE event=(HANDLE)(ULONG_PTR)atoi(s),hidden=(HANDLE)(ULONG_PTR)atoi(sep);
        HANDLE mapping=(HANDLE)(ULONG_PTR)atoi(last);
        CHECK(GetHandleInformation(event,&n) && n==HANDLE_FLAG_INHERIT && SetEvent(event));
        CHECK(!GetHandleInformation(hidden,&n) && GetLastError()==ERROR_INVALID_HANDLE);
        HANDLE restricted=(HANDLE)(ULONG_PTR)atoi(data);
        CHECK(GetHandleInformation(restricted,&n) && n==HANDLE_FLAG_INHERIT);
        CHECK(!MapViewOfFile(restricted,FILE_MAP_WRITE,0,0,0) && GetLastError()==ERROR_ACCESS_DENIED);
        const char *from=MapViewOfFile(restricted,FILE_MAP_READ,0,0,0);
        HANDLE opened=OpenFileMappingA(FILE_MAP_WRITE,FALSE,"Vùng 🌏");
        char *to=MapViewOfFile(opened,FILE_MAP_WRITE,0,0,0);
        CHECK(from && to && !strcmp(from,"parent") && !strcmp(to,"parent"));
        memcpy(to,"child",6);
        CHECK(!strcmp(from,"child") && FlushViewOfFile(to,0)); /* leave both views and handles for process exit */
        CHECK(GetHandleInformation(mapping,&n) && n==HANDLE_FLAG_INHERIT);
        char *view=MapViewOfFile(mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,0);
        HANDLE disk=OpenFileMappingW(FILE_MAP_READ,FALSE,L"Local\\SfDisk");
        const char *other=MapViewOfFile(disk,FILE_MAP_READ,0,0,0);
        CHECK(view && other && !strcmp(view,"before!") && other[32]=='A' && other[4096]=='D');
        HANDLE file=CreateFileA("C:/Shared.bin",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
        HANDLE independent=CreateFileMappingA(file,NULL,PAGE_READWRITE,0,4096,NULL);
        char *separate=MapViewOfFile(independent,FILE_MAP_WRITE,0,0,0);
        CHECK(separate && !memcmp(separate+32,"AC",2) && CloseHandle(independent));
        separate[34]='E';
        OVERLAPPED at={.Offset=35};
        CHECK(WriteFile(file,"F",1,&n,&at) && n==1 && CloseHandle(file));
        memcpy(view,"from-child",11);
        CHECK(!strcmp(other,"from-child") && !strcmp(separate,"from-child") && !memcmp(other+32,"ACEF",4));
        CHECK(UnmapViewOfFile(other) && CloseHandle(disk) && FlushViewOfFile(view,0) && UnmapViewOfFile(view));
        file=CreateFileA("C:/Exit.bin",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
        independent=CreateFileMappingA(file,NULL,PAGE_READWRITE,0,9,NULL);
        char *on_exit=MapViewOfFile(independent,FILE_MAP_WRITE,0,0,0);
        CHECK(on_exit && CloseHandle(independent) && CloseHandle(file));
        memcpy(on_exit,"exit-save",9); /* no other view can flush this file */
        HANDLE notify=OpenEventW(EVENT_MODIFY_STATE,FALSE,L"Thử 🌏");
        HANDLE mutex=OpenMutexA(SYNCHRONIZE,FALSE,"SfMutex");
        HANDLE sem=OpenSemaphoreW(SEMAPHORE_MODIFY_STATE,FALSE,L"Local\\SfSemaphore");
        CHECK(notify && SetEvent(notify) && sem && ReleaseSemaphore(sem,1,NULL));
        CHECK(mutex && WaitForSingleObject(mutex,0)==WAIT_TIMEOUT);
        CHECK(CloseHandle(notify) && CloseHandle(event) && CloseHandle(mutex) && CloseHandle(sem) && CloseHandle(mapping));
        CHECK(WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),argv[2],7,&n,NULL) && n==7);
        return 0x12340025;
    }
    if (argc>1) {
        char env[64];
        CHECK(argc==4 && !strcmp(argv[1],"Việt Nam 🌏") && !*argv[2] && !strcmp(argv[3],"a\"b\\"));
        CHECK(strstr(GetCommandLineA(),"\"Việt Nam 🌏\" \"\" \"a\\\"b\\\\\""));
        CHECK(GetEnvironmentVariableA("sf_test",env,sizeof(env)) && !strcmp(env,"hello guest"));
        puts("[pass] UTF-8 argv, escaped quotes, environment");
    }
    puts("[pass] Windows 10 x64 MSVCRT, IsWow64Process2, process time");
    threads();
    folders();
    files();
    return 0;
}
