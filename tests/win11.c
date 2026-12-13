#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <stdio.h>

NTSYSAPI NTSTATUS NTAPI NtLoadDriver(PUNICODE_STRING);
NTSYSAPI NTSTATUS NTAPI NtUnloadDriver(PUNICODE_STRING);
NTSYSAPI NTSTATUS NTAPI NtCreateSection(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,PLARGE_INTEGER,ULONG,ULONG,HANDLE);
NTSYSAPI NTSTATUS NTAPI NtOpenSection(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES);
NTSYSAPI NTSTATUS NTAPI NtQuerySection(HANDLE,ULONG,PVOID,SIZE_T,PSIZE_T);
NTSYSAPI NTSTATUS NTAPI NtMapViewOfSection(HANDLE,HANDLE,PVOID *,ULONG_PTR,SIZE_T,PLARGE_INTEGER,PSIZE_T,ULONG,ULONG,ULONG);
NTSYSAPI NTSTATUS NTAPI NtFlushVirtualMemory(HANDLE,PVOID *,PSIZE_T,PIO_STATUS_BLOCK);
void file_operations(void);
void display_operations(void);
typedef struct { void *base; ULONG attributes; LARGE_INTEGER size; } SectionInfo;
#define CHECK(x) do { if (!(x)) { puts("FAIL win11 " #x); ExitProcess(1); } } while (0)

static void inspect_child(DWORD pid) {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    PROCESSENTRY32 p={.dwSize=sizeof(p)};
    CHECK(snapshot!=INVALID_HANDLE_VALUE && Process32First(snapshot,&p));
    while (p.th32ProcessID!=pid) CHECK(Process32Next(snapshot,&p));
    CHECK(p.th32ParentProcessID==GetCurrentProcessId() && p.cntThreads==1 && !strcmp(p.szExeFile,"win10.exe"));
    CHECK(CloseHandle(snapshot));
    CHECK(!OpenProcess(PROCESS_VM_READ,FALSE,pid) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!OpenProcess(PROCESS_TERMINATE,FALSE,pid) && GetLastError()==ERROR_ACCESS_DENIED);
    HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,TRUE,pid),token,dup,me=GetCurrentProcess();
    DWORD n,session;
    CHECK(h && GetProcessId(h)==pid && GetHandleInformation(h,&n) && n==HANDLE_FLAG_INHERIT);
    CHECK(!DuplicateHandle(me,h,me,&dup,PROCESS_ALL_ACCESS,FALSE,0) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(WaitForSingleObject(h,0)==WAIT_FAILED && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(GetProcessHandleCount(h,&n) && n>=3 && ProcessIdToSessionId(pid,&session));
    CHECK(OpenProcessToken(h,TOKEN_QUERY,&token));
    DWORD id;
    CHECK(GetTokenInformation(token,TokenSessionId,&id,sizeof(id),&n) && n==4 && id==session);
    CHECK(!GetTokenInformation(h,TokenType,&id,sizeof(id),&n) && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(CloseHandle(token) && !OpenProcessToken(h,TOKEN_ADJUST_PRIVILEGES,&token) && GetLastError()==ERROR_ACCESS_DENIED);
    WCHAR path[MAX_PATH]; n=1;
    CHECK(!QueryFullProcessImageNameW(h,0,path,&n) && GetLastError()==ERROR_INSUFFICIENT_BUFFER);
    n=MAX_PATH;
    CHECK(QueryFullProcessImageNameW(h,0,path,&n) && n==wcslen(path) && !wcscmp(path,L"C:\\Apps\\win10.exe"));
    CHECK(GetModuleFileNameExW(h,NULL,path,MAX_PATH)==n && !wcscmp(path,L"C:\\Apps\\win10.exe"));
    PROCESS_MEMORY_COUNTERS_EX mem;
    CHECK(GetProcessMemoryInfo(h,(void *)&mem,sizeof(mem)) && mem.cb==sizeof(mem) && mem.PrivateUsage);
    CHECK(mem.WorkingSetSize>=mem.PrivateUsage && mem.PeakWorkingSetSize>=mem.WorkingSetSize);
    HANDLE sync=OpenProcess(SYNCHRONIZE,FALSE,pid);
    CHECK(sync && WaitForSingleObject(sync,0)==WAIT_TIMEOUT);
    CHECK(!GetProcessHandleCount(sync,&n) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CloseHandle(sync) && CloseHandle(h));
    if (GetCurrentProcessId()!=1) { /* SFOS has an ELF init, direct PE boots run as PID 1. */
        h=OpenProcess(PROCESS_QUERY_INFORMATION,FALSE,1);
        CHECK(h && GetModuleFileNameExW(h,NULL,path,MAX_PATH) && path[0]=='Z');
        CHECK(GetProcessMemoryInfo(h,(void *)&mem,sizeof(mem)) && mem.WorkingSetSize && CloseHandle(h));
    }
    puts("[pass] ELF and PE image paths, parent PID, memory, session, token and handle rights");
}
static void counters(void) {
    PERFORMANCE_INFORMATION stats;
    CHECK(GetPerformanceInfo(&stats,sizeof(stats)) && stats.ProcessCount>=1 &&
          stats.ThreadCount>=stats.ProcessCount && stats.HandleCount && stats.PhysicalTotal>stats.PhysicalAvailable);
    PDH_HQUERY query;
    PDH_HCOUNTER busy,idle,bad;
    PDH_FMT_COUNTERVALUE a,b;
    CHECK(!PdhOpenQueryW(NULL,0,&query));
    CHECK((DWORD)PdhAddEnglishCounterW(query,L"\\Processor(1)\\% Idle Time",0,&bad)==PDH_CSTATUS_NO_COUNTER);
    CHECK(!PdhAddEnglishCounterW(query,L"\\Processor(0)\\% Idle Time",0,&idle));
    CHECK(!PdhAddEnglishCounterW(query,L"\\Processor(_Total)\\% Processor Time",0,&busy));
    CHECK(!PdhCollectQueryData(query));
    CHECK((DWORD)PdhGetFormattedCounterValue(idle,PDH_FMT_DOUBLE,NULL,&a)==PDH_INVALID_DATA);
    FILETIME before,after,system,user;
    CHECK(GetSystemTimes(&before,NULL,NULL));
    Sleep(100);
    CHECK(GetSystemTimes(&after,&system,&user) && CompareFileTime(&after,&before)>0 && CompareFileTime(&system,&after)>=0);
    CHECK(!PdhCollectQueryData(query) && !PdhGetFormattedCounterValue(idle,PDH_FMT_DOUBLE,NULL,&a));
    CHECK(!PdhGetFormattedCounterValue(busy,PDH_FMT_DOUBLE,NULL,&b));
    CHECK(a.doubleValue>0 && b.doubleValue>=0 && a.doubleValue+b.doubleValue>99.99 && a.doubleValue+b.doubleValue<100.01);
    CHECK(!PdhRemoveCounter(idle) && !PdhCloseQuery(query));
    CHECK((DWORD)PdhGetFormattedCounterValue(busy,PDH_FMT_DOUBLE,NULL,&b)==PDH_INVALID_HANDLE);
    WCHAR volume[MAX_PATH],fs[16],root[8]; DWORD n;
    HANDLE volumes=FindFirstVolumeW(volume,MAX_PATH);
    CHECK(volumes!=INVALID_HANDLE_VALUE && GetDriveTypeW(volume)==DRIVE_FIXED);
    CHECK(GetVolumeInformationW(volume,NULL,0,NULL,NULL,NULL,fs,16) && !wcscmp(fs,L"ext4"));
    CHECK(GetVolumePathNamesForVolumeNameW(volume,root,8,&n) && n==5 && !wcscmp(root,L"C:\\") && !root[4]);
    ULARGE_INTEGER total,available;
    CHECK(GetDiskFreeSpaceExW(volume,&available,&total,NULL) && total.QuadPart>available.QuadPart);
    CHECK(!FindNextVolumeW(volumes,volume,MAX_PATH) && GetLastError()==ERROR_NO_MORE_FILES && FindVolumeClose(volumes));
    HANDLE drive=CreateFileW(L"\\\\.\\C:",0,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    DISK_PERFORMANCE d1,d2;
    CHECK(drive!=INVALID_HANDLE_VALUE);
    CHECK(!DeviceIoControl(drive,IOCTL_DISK_PERFORMANCE,NULL,0,&d1,sizeof(d1)-1,&n,NULL) && GetLastError()==ERROR_INSUFFICIENT_BUFFER);
    CHECK(DeviceIoControl(drive,IOCTL_DISK_PERFORMANCE,NULL,0,&d1,sizeof(d1),&n,NULL) && n==sizeof(d1));
    CHECK(d1.ReadCount && d1.BytesRead.QuadPart && d1.QueryTime.QuadPart>=d1.IdleTime.QuadPart);
    IO_COUNTERS io1,io2;
    HANDLE f=CreateFileA("C:/Counters.bin",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    CHECK(f!=INVALID_HANDLE_VALUE && GetProcessIoCounters(GetCurrentProcess(),&io1));
    CHECK(WriteFile(f,"disk",4,&n,NULL) && n==4 && FlushFileBuffers(f) && CloseHandle(f));
    CHECK(GetProcessIoCounters(GetCurrentProcess(),&io2) && io2.WriteOperationCount==io1.WriteOperationCount+1 &&
          io2.WriteTransferCount==io1.WriteTransferCount+4);
    CHECK(DeviceIoControl(drive,IOCTL_DISK_PERFORMANCE,NULL,0,&d2,sizeof(d2),&n,NULL));
    CHECK(d2.WriteCount>d1.WriteCount && d2.BytesWritten.QuadPart>d1.BytesWritten.QuadPart && d2.WriteTime.QuadPart>d1.WriteTime.QuadPart);
    CHECK(CloseHandle(drive) && DeleteFileA("C:/Counters.bin"));
    puts("[pass] PDH interval, system times, volume GUID, disk and process I/O counters");
}
static void sections(void) {
    HANDLE me=GetCurrentProcess(),section,alias,reader,writer,dup;
    UNICODE_STRING name;
    RtlInitUnicodeString(&name,L"SfView");
    OBJECT_ATTRIBUTES attr;
    InitializeObjectAttributes(&attr,&name,0,NULL,NULL);
    LARGE_INTEGER size={.QuadPart=4097};
    CHECK(!NtCreateSection(&section,SECTION_QUERY|SECTION_MAP_READ|SECTION_MAP_WRITE,&attr,&size,PAGE_READWRITE,SEC_COMMIT,NULL));
    CHECK((DWORD)NtCreateSection(&alias,SECTION_MAP_READ,&attr,&size,PAGE_READONLY,SEC_COMMIT,NULL)==0xc0000035);
    CHECK(!OpenFileMappingA(FILE_MAP_READ,FALSE,"sfview") && GetLastError()==ERROR_FILE_NOT_FOUND);
    RtlInitUnicodeString(&name,L"sfview");
    attr.Attributes=OBJ_CASE_INSENSITIVE;
    CHECK(!NtOpenSection(&reader,SECTION_MAP_READ,&attr));
    SectionInfo info;
    SIZE_T len=0;
    CHECK((DWORD)NtQuerySection(reader,0,&info,sizeof(info),&len)==0xc0000022);
    CHECK((DWORD)NtQuerySection(section,0,&info,sizeof(info)-1,&len)==0xc0000004);
    CHECK(!NtQuerySection(section,0,&info,sizeof(info),&len) && len==sizeof(info));
    CHECK(!info.base && info.attributes==SEC_COMMIT && info.size.QuadPart==8192);
    CHECK(!CreateEventW(NULL,TRUE,FALSE,L"Local\\SfView") && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!OpenFileMappingA(FILE_MAP_READ,FALSE,"Global\\SfView") && GetLastError()==ERROR_FILE_NOT_FOUND);
    alias=CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE|SEC_COMMIT,0,1,"Local\\SfView");
    CHECK(alias && GetLastError()==ERROR_ALREADY_EXISTS);
    writer=OpenFileMappingW(FILE_MAP_WRITE,TRUE,L"SfView");
    DWORD flags;
    CHECK(writer && GetHandleInformation(writer,&flags) && flags==HANDLE_FLAG_INHERIT);
    CHECK(!MapViewOfFile(writer,FILE_MAP_READ,0,0,0) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!MapViewOfFile(reader,FILE_MAP_WRITE,0,0,0) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!DuplicateHandle(me,reader,me,&dup,SECTION_MAP_WRITE,FALSE,0) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!MapViewOfFile(alias,FILE_MAP_READ,0,4096,1) && GetLastError()==ERROR_MAPPED_ALIGNMENT);
    CHECK(!MapViewOfFile(alias,FILE_MAP_READ,0,0,8193) && GetLastError()==ERROR_INVALID_PARAMETER);
    void *base=NULL;
    len=0;
    CHECK(!NtMapViewOfSection(writer,me,&base,0,0,NULL,&len,2,0,PAGE_READWRITE) && len==8192);
    BYTE *shared=base,*ro=MapViewOfFile(reader,FILE_MAP_READ,0,0,0);
    CHECK(ro && !shared[0] && !shared[8191]);
    shared[8191]=73;
    CHECK(ro[8191]==73 && !VirtualProtect(ro,1,PAGE_READWRITE,&flags) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(VirtualProtect(ro,1,PAGE_NOACCESS,&flags) && flags==PAGE_READONLY);
    CHECK(!MapViewOfFileEx(alias,FILE_MAP_READ,0,0,1,ro) && GetLastError()==ERROR_INVALID_ADDRESS);
    CHECK(VirtualProtect(ro,1,PAGE_WRITECOPY,&flags) && flags==PAGE_NOACCESS);
    ro[0]=42;
    CHECK(!shared[0] && ro[0]==42 && !VirtualProtect(ro,1,PAGE_READWRITE,&flags));
    CHECK(UnmapViewOfFile(ro+4100));
    MEMORY_BASIC_INFORMATION m;
    CHECK(VirtualQuery(ro,&m,sizeof(m))==sizeof(m) && m.State==MEM_FREE && !m.AllocationBase && m.RegionSize>=8192);
    CHECK(MapViewOfFileEx(alias,FILE_MAP_READ,0,0,0,ro)==ro && !ro[0] && ro[8191]==73);
    CHECK(CloseHandle(section) && CloseHandle(reader) && CloseHandle(writer) && CloseHandle(alias));
    CHECK(!OpenFileMappingW(FILE_MAP_READ,FALSE,L"SfView") && GetLastError()==ERROR_FILE_NOT_FOUND);
    CHECK(!CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,0,"SfView") && GetLastError()==ERROR_INVALID_PARAMETER);
    section=CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,8192,"SfView");
    CHECK(section && GetLastError()==ERROR_SUCCESS);
    BYTE *fresh=MapViewOfFile(section,FILE_MAP_ALL_ACCESS,0,0,0);
    CHECK(fresh && !fresh[8191] && ro[8191]==73 && shared[8191]==73);
    base=shared+4095; len=2;
    IO_STATUS_BLOCK io;
    CHECK(!NtFlushVirtualMemory(me,&base,&len,&io) && base==shared && len==8192 && !io.Status && io.Information==len);
    CHECK(UnmapViewOfFile(shared) && UnmapViewOfFile(ro) && UnmapViewOfFile(fresh) && CloseHandle(section));
    puts("[pass] NT sections, named pagefile rights, fixed views and name reuse after last handle");
}
static SIZE_T private_usage(void) {
    PROCESS_MEMORY_COUNTERS_EX mem;
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(),(void *)&mem,sizeof(mem)) && mem.cb==sizeof(mem));
    return mem.PrivateUsage;
}
static void copy_views(HANDLE file,HANDLE mapping,char *view) {
    SIZE_T before=private_usage();
    char *copy=MapViewOfFile(mapping,FILE_MAP_COPY,0,0,0);
    MEMORY_BASIC_INFORMATION m;
    CHECK(copy && VirtualQuery(copy,&m,sizeof(m))==sizeof(m) && m.Type==MEM_MAPPED &&
          m.Protect==PAGE_WRITECOPY && m.AllocationProtect==PAGE_WRITECOPY && m.RegionSize==17*4096);
    view[32]='A';
    CHECK(copy[32]=='A' && private_usage()==before);
    copy[32]='B';
    CHECK(private_usage()==before+4096);
    CHECK(view[32]=='A' && VirtualQuery(copy,&m,sizeof(m))==sizeof(m) && m.RegionSize==4096 &&
          m.AllocationProtect==PAGE_WRITECOPY && m.Protect==PAGE_READWRITE && m.Type==MEM_MAPPED);
    view[33]='C'; view[4096]='D';
    CHECK(!copy[33] && copy[4096]=='D');
    DWORD n;
    OVERLAPPED at={0};
    CHECK(ReadFile(file,copy+4096,8,&n,&at) && n==8 && !strcmp(copy+4096,"before!") && view[4096]=='D');
    CHECK(private_usage()==before+8192 && FlushViewOfFile(copy,0) && UnmapViewOfFile(copy+1));
    CHECK(private_usage()==before);
    char original[2]; at.Offset=32;
    CHECK(ReadFile(file,original,2,&n,&at) && n==2 && !memcmp(original,"AC",2));
    puts("[pass] copy-on-write isolation, user and ReadFile stores, private commit +4096/+8192/reclaimed");
}
static void file_views(void) {
    DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,access=GENERIC_READ|GENERIC_WRITE,n;
    HANDLE file=CreateFileA("C:/Views.bin",access,sharing,NULL,CREATE_ALWAYS,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && CreateHardLinkW(L"C:/Twin.bin",L"C:/Views.bin",NULL));
    HANDLE other=CreateFileA("C:/Twin.bin",access,sharing,NULL,OPEN_EXISTING,0,NULL);
    CHECK(other!=INVALID_HANDLE_VALUE);
    HANDLE small=CreateFileMappingA(file,NULL,PAGE_READWRITE,0,5,NULL);
    char *a=MapViewOfFile(small,FILE_MAP_WRITE,0,0,0);
    CHECK(a && CloseHandle(small));
    a[0]='a';
    HANDLE large=CreateFileMappingA(other,NULL,PAGE_READWRITE,0,8192,NULL);
    char *b=MapViewOfFile(large,FILE_MAP_WRITE,0,0,0);
    CHECK(b && b[0]=='a' && !b[5] && !b[8191]);
    b[1]='b'; b[8191]='z';
    OVERLAPPED at={.Offset=2};
    CHECK(a[1]=='b' && WriteFile(file,"c",1,&n,&at) && n==1 && a[2]=='c' && b[2]=='c');
    a[3]='d';
    char buf[4];
    CHECK(ReadFile(other,buf,4,&n,NULL) && n==4 && !memcmp(buf,"abcd",4));
    CHECK(!SetEndOfFile(other) && GetLastError()==ERROR_USER_MAPPED_FILE);
    CHECK(CreateFileA("C:/Views.bin",access,sharing,NULL,CREATE_ALWAYS,0,NULL)==INVALID_HANDLE_VALUE &&
          GetLastError()==ERROR_USER_MAPPED_FILE);
    CHECK(!DeleteFileA("C:/Twin.bin") && !DeleteFileA("C:/Views.bin"));
    CHECK(CreateDirectoryA("C:/Staging",NULL) && MoveFileA("C:/Twin.bin","C:/Staging/Twin.bin"));
    CHECK(MoveFileA("C:/Staging","C:/FinalViews"));
    CHECK(GetFileAttributesA("C:/Staging/Twin.bin")==INVALID_FILE_ATTRIBUTES);
    HANDLE replace=CreateFileA("C:/Replace.bin",access,sharing,NULL,CREATE_ALWAYS,0,NULL);
    CHECK(replace!=INVALID_HANDLE_VALUE && CloseHandle(replace));
    CHECK(!MoveFileExW(L"C:/Replace.bin",L"C:/FinalViews/Twin.bin",MOVEFILE_REPLACE_EXISTING) &&
          DeleteFileA("C:/Replace.bin"));
    CHECK(CloseHandle(large) && UnmapViewOfFile(b));
    CHECK(!SetEndOfFile(other) && GetLastError()==ERROR_USER_MAPPED_FILE);
    a[4]='e';
    CHECK(UnmapViewOfFile(a) && SetFilePointer(file,0,NULL,FILE_BEGIN)==0);
    char result[5];
    CHECK(ReadFile(file,result,5,&n,NULL) && n==5 && !memcmp(result,"abcde",5));
    at.Offset=8191;
    CHECK(ReadFile(file,buf,1,&n,&at) && n==1 && buf[0]=='z');
    CHECK(SetEndOfFile(other) && GetFileSize(file,NULL)==4);
    CHECK(CloseHandle(file) && CloseHandle(other) && DeleteFileA("C:/FinalViews/Twin.bin") &&
          RemoveDirectoryA("C:/FinalViews") && DeleteFileA("C:/Views.bin"));
    puts("[pass] independent file sections, hard links, mixed I/O, rename, extension, truncation and unmap writeback");
}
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
    HANDLE file=CreateFileW(L"C:/Shared.bin",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,CREATE_ALWAYS,0,NULL);
    DWORD n; char initial[]="before!";
    CHECK(!CreateFileMappingA(file,NULL,PAGE_READONLY,0,0,NULL) && GetLastError()==ERROR_FILE_INVALID);
    CHECK(file!=INVALID_HANDLE_VALUE && WriteFile(file,initial,sizeof(initial),&n,NULL) && n==sizeof(initial));
    HANDLE mapping=CreateFileMappingW(file,&attr,PAGE_READWRITE,0,65536+7,L"SfDisk");
    char *view=MapViewOfFile(mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,0);
    CHECK(mapping && view && !strcmp(view,initial));
    SectionInfo section;
    CHECK(!NtQuerySection(mapping,0,&section,sizeof(section),NULL) && section.attributes==SEC_FILE && section.size.QuadPart==65536+7);
    copy_views(file,mapping,view);
    HANDLE duplicate,me=GetCurrentProcess();
    CHECK(DuplicateHandle(me,mapping,me,&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS));
    const char *tail=MapViewOfFile(duplicate,FILE_MAP_READ,0,65536,0);
    CHECK(tail && CloseHandle(duplicate) && !VirtualFree(view,0,MEM_RELEASE));
    MEMORY_BASIC_INFORMATION info;
    CHECK(VirtualQuery(view+65536,&info,sizeof(info))==sizeof(info) && info.Type==MEM_MAPPED &&
          info.AllocationBase==view && info.Protect==PAGE_READWRITE);
    DWORD old;
    CHECK(!VirtualProtect((void *)tail,1,PAGE_READWRITE,&old));
    HANDLE data=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,4096,L"Local\\Vùng 🌏");
    char *message=MapViewOfFile(data,FILE_MAP_WRITE,0,0,0);
    CHECK(message && DuplicateHandle(me,data,me,&duplicate,FILE_MAP_READ,TRUE,0));
    memcpy(message,"parent",7);
    char handles[48];
    CHECK(snprintf(handles,sizeof(handles),"%u %u %u %u",(unsigned)(ULONG_PTR)event,(unsigned)(ULONG_PTR)hidden,
                   (unsigned)(ULONG_PTR)mapping,(unsigned)(ULONG_PTR)duplicate)>0);
    CHECK(SetEnvironmentVariableA("SF_HANDLES",handles));
    STARTUPINFOW si;
    GetStartupInfoW(&si);
    si.dwFlags=STARTF_USESTDHANDLES; si.hStdOutput=write;
    CHECK(DuplicateHandle(me,file,me,&si.hStdInput,GENERIC_READ,TRUE,0));
    CHECK(DuplicateHandle(me,file,me,&si.hStdError,FILE_APPEND_DATA,TRUE,0));
    PROCESS_INFORMATION pi;
    WCHAR line[]=L"win10.exe --child \"42 🌏\"";
    CHECK(SetEnvironmentVariableW(L"SF_PARENT",L"child value"));
    CHECK(CreateProcessW(NULL,line,NULL,NULL,TRUE,CREATE_SUSPENDED,NULL,L"Z:/root",&si,&pi));
    CHECK(CloseHandle(si.hStdInput) && CloseHandle(si.hStdError));
    CHECK(CloseHandle(duplicate) && CloseHandle(data)); /* only the child holds the name */
    inspect_child(pi.dwProcessId);
    DWORD code;
    CHECK(CloseHandle(write) && GetExitCodeProcess(pi.hProcess,&code) && code==STILL_ACTIVE);
    CHECK(ResumeThread(pi.hThread)==1 && WaitForSingleObjectEx(pi.hProcess,5000,FALSE)==WAIT_OBJECT_0);
    CHECK(GetExitCodeProcess(pi.hProcess,&code) && code==0x12340025);
    FILETIME start,end,kernel,user;
    CHECK(GetProcessTimes(pi.hProcess,&start,&end,&kernel,&user) && CompareFileTime(&end,&start)>=0);
    CHECK((user.dwLowDateTime || user.dwHighDateTime) && (kernel.dwLowDateTime || kernel.dwHighDateTime));
    CHECK(!OpenProcess(PROCESS_QUERY_INFORMATION,FALSE,pi.dwProcessId) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(GetExitCodeThread(pi.hThread,&code) && code==0x12340025);
    CHECK(!strcmp(message,"child") && !OpenFileMappingA(FILE_MAP_READ,FALSE,"Vùng 🌏") && GetLastError()==ERROR_FILE_NOT_FOUND);
    CHECK(UnmapViewOfFile(message));
    puts("[pass] named mappings across processes, inherited read-only access and child cleanup");
    char appended;
    CHECK(GetFileSize(file,NULL)==65536+8 && SetFilePointer(file,-1,NULL,FILE_END)==65536+7);
    CHECK(ReadFile(file,&appended,1,&n,NULL) && n==1 && appended=='!');
    CHECK(SetFilePointer(file,-1,NULL,FILE_END)==65536+7 && SetEndOfFile(file));
    puts("[pass] redirected stdin and stderr retain separate read-only and append-only rights");
    CHECK(!strcmp(view,"from-child") && view[34]=='E' && view[35]=='F' && CloseHandle(mapping) && CloseHandle(file));
    memcpy(view+65536,"persist",7);
    CHECK(!memcmp(tail,"persist",7) && FlushViewOfFile(view+65536,7));
    view[36]='G';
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
    counters();
    sections();
    file_views();
    file_operations();
    display_operations();
    child();
    device();
    return 0;
}
