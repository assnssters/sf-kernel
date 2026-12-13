#include <windows.h>
#include <winternl.h>
#include <stdio.h>

NTSYSAPI NTSTATUS NTAPI NtLoadDriver(PUNICODE_STRING);
NTSYSAPI NTSTATUS NTAPI NtUnloadDriver(PUNICODE_STRING);
#define CHECK(x) do { if (!(x)) { puts("FAIL win11 " #x); ExitProcess(1); } } while (0)

static void child(void) {
    HANDLE read,write;
    SECURITY_ATTRIBUTES attr={sizeof(attr),NULL,TRUE};
    CHECK(CreatePipe(&read,&write,&attr,0));
    DWORD flags;
    CHECK(GetHandleInformation(read,&flags) && flags==HANDLE_FLAG_INHERIT);
    CHECK(SetHandleInformation(read,HANDLE_FLAG_INHERIT|HANDLE_FLAG_PROTECT_FROM_CLOSE,HANDLE_FLAG_PROTECT_FROM_CLOSE));
    CHECK(!CloseHandle(read) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(SetHandleInformation(read,HANDLE_FLAG_PROTECT_FROM_CLOSE,0));
    CHECK(GetHandleInformation(read,&flags) && !flags);
    CHECK(GetHandleInformation(write,&flags) && flags==HANDLE_FLAG_INHERIT);
    HANDLE event=CreateEventExW(&attr,NULL,0,EVENT_ALL_ACCESS);
    HANDLE hidden=CreateEventA(NULL,TRUE,FALSE,NULL);
    HANDLE named=CreateEventW(NULL,FALSE,FALSE,L"Local\\Thử 🌏");
    CHECK(event && hidden && named && GetLastError()==ERROR_SUCCESS);
    HANDLE alias=CreateEventA(NULL,TRUE,TRUE,"Thử 🌏");
    CHECK(alias && GetLastError()==ERROR_ALREADY_EXISTS && WaitForSingleObject(alias,0)==WAIT_TIMEOUT);
    CHECK(!CreateMutexW(NULL,FALSE,L"Thử 🌏") && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!OpenEventW(SYNCHRONIZE,FALSE,L"thử 🌏") && GetLastError()==ERROR_FILE_NOT_FOUND);
    HANDLE mutex=CreateMutexW(NULL,TRUE,L"SfMutex"),sem=CreateSemaphoreA(NULL,0,2,"SfSemaphore");
    CHECK(mutex && sem);
    HANDLE file=CreateFileW(L"C:/Shared.bin",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    DWORD n; char initial[]="before!";
    CHECK(file!=INVALID_HANDLE_VALUE && WriteFile(file,initial,sizeof(initial),&n,NULL) && n==sizeof(initial));
    HANDLE mapping=CreateFileMappingW(file,&attr,PAGE_READWRITE,0,65536+7,NULL);
    char *view=MapViewOfFile(mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,0);
    CHECK(mapping && view && !strcmp(view,initial));
    HANDLE duplicate,me=GetCurrentProcess();
    CHECK(DuplicateHandle(me,mapping,me,&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS));
    const char *tail=MapViewOfFile(duplicate,FILE_MAP_READ,0,65536,0);
    CHECK(tail && CloseHandle(duplicate) && !VirtualFree(view,0,MEM_RELEASE));
    MEMORY_BASIC_INFORMATION info;
    CHECK(VirtualQuery(view+65536,&info,sizeof(info))==sizeof(info) && info.Type==MEM_MAPPED &&
          info.AllocationBase==view && info.Protect==PAGE_READWRITE);
    DWORD old;
    CHECK(!VirtualProtect((void *)tail,1,PAGE_READWRITE,&old));
    char handles[48];
    CHECK(snprintf(handles,sizeof(handles),"%u %u %u",(unsigned)(ULONG_PTR)event,(unsigned)(ULONG_PTR)hidden,
                   (unsigned)(ULONG_PTR)mapping)>0);
    CHECK(SetEnvironmentVariableA("SF_HANDLES",handles));
    STARTUPINFOW si;
    GetStartupInfoW(&si);
    si.dwFlags=STARTF_USESTDHANDLES; si.hStdOutput=write;
    PROCESS_INFORMATION pi;
    WCHAR line[]=L"win10.exe --child \"42 🌏\"";
    CHECK(SetEnvironmentVariableW(L"SF_PARENT",L"child value"));
    CHECK(CreateProcessW(NULL,line,NULL,NULL,TRUE,CREATE_SUSPENDED,NULL,L"Z:/root",&si,&pi));
    DWORD code;
    CHECK(CloseHandle(write) && GetExitCodeProcess(pi.hProcess,&code) && code==STILL_ACTIVE);
    CHECK(ResumeThread(pi.hThread)==1 && WaitForSingleObjectEx(pi.hProcess,5000,FALSE)==WAIT_OBJECT_0);
    CHECK(GetExitCodeProcess(pi.hProcess,&code) && code==0x12340025);
    CHECK(GetExitCodeThread(pi.hThread,&code) && code==0x12340025);
    CHECK(!strcmp(view,"from-child") && CloseHandle(mapping) && CloseHandle(file));
    memcpy(view+65536,"persist",7);
    CHECK(!memcmp(tail,"persist",7) && FlushViewOfFile(view+65536,7));
    CHECK(UnmapViewOfFile(tail) && UnmapViewOfFile(view) && !FlushViewOfFile(view,0));
    HANDLE signals[]={event,alias,sem};
    CHECK(WaitForMultipleObjects(3,signals,TRUE,0)==WAIT_OBJECT_0 && WaitForSingleObject(named,0)==WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(hidden,0)==WAIT_TIMEOUT && ReleaseMutex(mutex));
    CHECK(CloseHandle(event) && CloseHandle(hidden) && CloseHandle(alias) && CloseHandle(named));
    CHECK(!OpenEventA(SYNCHRONIZE,FALSE,"Thử 🌏") && GetLastError()==ERROR_FILE_NOT_FOUND);
    CHECK(CloseHandle(mutex) && CloseHandle(sem) && SetEnvironmentVariableA("SF_HANDLES",NULL));
    file=CreateFileW(L"C:/Shared.bin",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    char persisted[16]={0};
    LARGE_INTEGER size;
    CHECK(file!=INVALID_HANDLE_VALUE && GetFileSizeEx(file,&size) && size.QuadPart==65536+7);
    CHECK(!CreateFileMappingW(file,NULL,PAGE_READWRITE,0,0,NULL) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(file!=INVALID_HANDLE_VALUE && ReadFile(file,persisted,sizeof("from-child"),&n,NULL) &&
          n==sizeof("from-child") && !strcmp(persisted,"from-child") && CloseHandle(file));
    puts("[pass] shared file mapping, read-only view, inherited and duplicated handles, partial flush");
    puts("[pass] inherited handle number, private handle excluded, named event, mutex, semaphore");
    char buf[16];
    CHECK(PeekNamedPipe(read,buf,2,NULL,&n,NULL) && n==7 && !memcmp(buf,"42",2));
    CHECK(ReadFile(read,buf,sizeof(buf),&n,NULL) && n==7 && !memcmp(buf,"42 🌏",n));
    CHECK(CloseHandle(read) && CloseHandle(pi.hProcess) && CloseHandle(pi.hThread));
    CHECK(SetEnvironmentVariableW(L"sf_parent",NULL));
    puts("[pass] CreateProcessW, suspended child, pipe, inherited environment, exit=0x12340025");
}
static LONG WINAPI exception(EXCEPTION_POINTERS *info) {
    EXCEPTION_RECORD *r=info->ExceptionRecord;
    if (r->ExceptionCode==0xe0420042 && r->NumberParameters==1 && r->ExceptionInformation[0]==42)
        return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}
static void runtime(void) {
    HANDLE heap=HeapCreate(0,4096,131072);
    CHECK(heap);
    BYTE *p=HeapAlloc(heap,HEAP_ZERO_MEMORY,4096);
    CHECK(p && p[4095]==0 && HeapSize(heap,0,p)==4096);
    p[0]=42; p=HeapReAlloc(heap,HEAP_ZERO_MEMORY,p,70000);
    CHECK(p && p[0]==42 && !p[69999] && HeapValidate(heap,0,NULL));
    CHECK(HeapFree(heap,0,p) && HeapCompact(heap,0)>0 && HeapDestroy(heap));
    SRWLOCK l=SRWLOCK_INIT;
    AcquireSRWLockShared(&l);
    CHECK(!TryAcquireSRWLockExclusive(&l));
    ReleaseSRWLockShared(&l);
    CHECK(TryAcquireSRWLockExclusive(&l)); ReleaseSRWLockExclusive(&l);
    SYSTEMTIME leap={.wYear=2024,.wMonth=2,.wDay=29,.wHour=23,.wMilliseconds=999},date;
    FILETIME ft;
    CHECK(SystemTimeToFileTime(&leap,&ft) && FileTimeToSystemTime(&ft,&date));
    CHECK(date.wYear==2024 && date.wDay==29 && date.wDayOfWeek==4 && date.wMilliseconds==999);
    leap.wYear++;
    CHECK(!SystemTimeToFileTime(&leap,&ft));
    HMODULE vc=LoadLibraryW(L"vcruntime140.dll");
    CHECK(vc && GetProcAddress(vc,"memcpy")==GetProcAddress(GetModuleHandleA("msvcrt.dll"),"memcpy"));
    CHECK(FreeLibrary(vc));
    LPTOP_LEVEL_EXCEPTION_FILTER previous=SetUnhandledExceptionFilter(exception);
    ULONG_PTR arg=42;
    RaiseException(0xe0420042,0,1,&arg);
    CHECK(SetUnhandledExceptionFilter(previous)==exception);
    puts("[pass] Win32 heap, SRW lock, leap day, VCRUNTIME, exception filter");
}
static void device(void) {
    const WCHAR image[]=L"C:\\Apps\\sfdevice.sys";
    const WCHAR service[]=L"SYSTEM\\CurrentControlSet\\Services\\SfExample";
    HKEY key;
    CHECK(!RegCreateKeyExW(HKEY_LOCAL_MACHINE,service,0,NULL,REG_OPTION_VOLATILE,KEY_ALL_ACCESS,NULL,&key,NULL));
    CHECK(!RegSetValueExW(key,L"ImagePath",0,REG_SZ,(const BYTE *)image,sizeof(image)));
    CHECK(!RegCloseKey(key));
    CHECK(!RegOpenKeyExW(HKEY_LOCAL_MACHINE,service,0,KEY_READ,&key));
    char path[64]; DWORD n=1,type;
    CHECK(RegQueryValueExA(key,"imagepath",NULL,&type,(BYTE *)path,&n)==ERROR_MORE_DATA);
    CHECK(n==sizeof("C:\\Apps\\sfdevice.sys") && type==REG_SZ);
    CHECK(!RegQueryValueExA(key,"ImagePath",NULL,NULL,(BYTE *)path,&n) && !strcmp(path,"C:\\Apps\\sfdevice.sys"));
    CHECK(!RegCloseKey(key));
    UNICODE_STRING name;
    RtlInitUnicodeString(&name,L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\SfExample");
    CHECK(!NtLoadDriver(&name));
    CHECK(NtLoadDriver(&name)!=0);
    HANDLE h=CreateFileW(L"\\\\.\\SfExample",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    CHECK(h!=INVALID_HANDLE_VALUE && NtUnloadDriver(&name)!=0);
    const DWORD code=CTL_CODE(FILE_DEVICE_UNKNOWN,0x800,METHOD_BUFFERED,FILE_READ_ACCESS);
    DWORD in=40,words[2];
    CHECK(!DeviceIoControl(h,code,&in,4,words,4,&n,NULL) && GetLastError()==ERROR_INSUFFICIENT_BUFFER);
    CHECK(DeviceIoControl(h,code,&in,4,words,8,&n,NULL) && n==8 && words[0]==41 && words[1]==3);
    CHECK(DeviceIoControl(h,code,&in,4,words,8,&n,NULL) && n==8 && words[0]==42 && words[1]==3);
    CHECK(CloseHandle(h) && !NtUnloadDriver(&name));
    CHECK(CreateFileW(L"\\\\.\\SfExample",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE);
    puts("[pass] Registry, sfdevice.sys DriverEntry, IOCTL=42, CPL=3, unload");
}

__attribute__((noinline)) static void unwind(void) {
    CONTEXT ctx={0};
    DWORD64 base,frame;
    void *data;
    RtlCaptureContext(&ctx);
    DWORD64 sp=ctx.Rsp;
    RUNTIME_FUNCTION *fn=RtlLookupFunctionEntry(ctx.Rip,&base,NULL);
    CHECK(fn && base==(DWORD64)GetModuleHandleW(NULL));
    RtlVirtualUnwind(UNW_FLAG_NHANDLER,base,ctx.Rip,fn,&ctx,&data,&frame,NULL);
    CHECK(ctx.Rsp>sp && ctx.Rip==(DWORD64)__builtin_return_address(0));
}
int main(void) {
    MACHINE_ATTRIBUTES attr;
    CHECK(GetMachineTypeAttributes(IMAGE_FILE_MACHINE_AMD64,&attr)==S_OK && (attr&UserEnabled));
    WCHAR tmp[MAX_PATH];
    CHECK(GetTempPath2W(MAX_PATH,tmp)>0 && GetFileAttributesW(tmp)!=INVALID_FILE_ATTRIBUTES &&
          (GetFileAttributesW(tmp)&FILE_ATTRIBUTE_DIRECTORY));
    HMODULE base=LoadLibraryExW(L"KernelBase.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(base && GetProcAddress(base,"GetTempPath2W")==GetProcAddress(GetModuleHandleA("kernel32"),"GetTempPath2W"));
    CHECK(FreeLibrary(base));
    unwind();
    puts("[pass] Windows 11 x64 UCRT, GetMachineTypeAttributes, GetTempPath2W, unwind");
    runtime();
    child();
    device();
    return 0;
}
