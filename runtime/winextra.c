#include "win.h"
#include <tlhelp32.h>
#include <psapi.h>

IMPORT LONG SfStats(SfStatsInfo *,ULONG_PTR);
IMPORT LONG NtQueryInformationProcess(HANDLE,DWORD,void *,DWORD,DWORD *);
IMPORT LONG NtCancelIoFileEx(HANDLE,void *,Io *);

static BOOL unsupported(void) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
EXPORT DWORD WINAPI GetProcessId(HANDLE h) {
    ULONG_PTR info[6];
    return success(NtQueryInformationProcess(h,0,info,sizeof(info),NULL))?info[4]:0;
}
EXPORT BOOL WINAPI ProcessIdToSessionId(DWORD pid,DWORD *id) {
    if (pid!=GetCurrentProcessId() || !id) return unsupported();
    return success(NtQueryInformationProcess(GetCurrentProcess(),24,id,sizeof(*id),NULL));
}
EXPORT BOOL WINAPI GetLogicalProcessorInformationEx(LOGICAL_PROCESSOR_RELATIONSHIP rel,
        PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX out,PDWORD size) {
    if (!size || (rel!=RelationProcessorCore && rel!=RelationAll && rel!=RelationGroup)) return unsupported();
    DWORD bytes=rel==RelationGroup?sizeof(*out):offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX,Processor)+sizeof(PROCESSOR_RELATIONSHIP);
    DWORD cap=*size; *size=bytes;
    if (!out || cap<bytes) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    for (DWORD i=0;i<bytes;i++) ((BYTE *)out)[i]=0;
    out->Size=bytes;
    if (rel==RelationGroup) {
        out->Relationship=rel;
        out->Group.ActiveGroupCount=out->Group.MaximumGroupCount=1;
        out->Group.GroupInfo->ActiveProcessorMask=out->Group.GroupInfo->ActiveProcessorCount=out->Group.GroupInfo->MaximumProcessorCount=1;
    } else {
        out->Relationship=RelationProcessorCore;
        out->Processor.GroupCount=1; out->Processor.GroupMask->Mask=1;
    }
    return TRUE;
}
EXPORT BOOL WINAPI SetThreadStackGuarantee(PULONG bytes) {
    if (!bytes || *bytes>=512*1024) return unsupported();
    ULONG old;
    __asm__ volatile("movl %%gs:0x308,%0":"=r"(old));
    if (*bytes>old) __asm__ volatile("movl %0,%%gs:0x308"::"r"((*bytes+4095)&~4095ul):"memory");
    *bytes=old; return TRUE;
}
EXPORT BOOL WINAPI SwitchToThread(void) { Sleep(0); return TRUE; }
EXPORT DWORD WINAPI SleepEx(DWORD ms,BOOL alertable) { (void)alertable; Sleep(ms); return 0; }
EXPORT BOOL WINAPI AttachConsole(DWORD pid) {
    (void)pid; DWORD mode;
    SetLastError(GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE),&mode)?ERROR_ACCESS_DENIED:ERROR_INVALID_HANDLE);
    return FALSE;
}
EXPORT SIZE_T WINAPI VirtualQueryEx(HANDLE process,LPCVOID ptr,PMEMORY_BASIC_INFORMATION out,SIZE_T n) {
    if (GetProcessId(process)!=GetCurrentProcessId()) return unsupported();
    return VirtualQuery(ptr,out,n);
}
EXPORT BOOL WINAPI ReadProcessMemory(HANDLE process,LPCVOID addr,LPVOID out,SIZE_T n,SIZE_T *done) {
    if (done) *done=0;
    if (GetProcessId(process)!=GetCurrentProcessId() || !out) return unsupported();
    for (SIZE_T i=0;i<n;) {
        MEMORY_BASIC_INFORMATION m;
        const BYTE *p=(const BYTE *)addr+i;
        if (!VirtualQuery(p,&m,sizeof(m)) || m.Protect==PAGE_NOACCESS) { SetLastError(ERROR_PARTIAL_COPY); return FALSE; }
        SIZE_T len=m.RegionSize-(p-(BYTE *)m.BaseAddress);
        if (len>n-i) len=n-i;
        for (SIZE_T j=0;j<len;j++) ((BYTE *)out)[i+j]=p[j];
        i+=len;
    }
    if (done) *done=n;
    return TRUE;
}
EXPORT BOOL WINAPI GlobalMemoryStatusEx(LPMEMORYSTATUSEX data) {
    SfStatsInfo st;
    if (!data || data->dwLength!=sizeof(*data) || !success(SfStats(&st,0))) return FALSE;
    *data=(MEMORYSTATUSEX){sizeof(*data),100-st.free*100/st.pages,st.pages*4096,st.free*4096,
        st.pages*4096,st.free*4096,0x7fffffe00000ull,st.free*4096,0};
    return TRUE;
}
EXPORT BOOL WINAPI K32GetPerformanceInfo(PPERFORMANCE_INFORMATION info,DWORD bytes) {
    SfStatsInfo st;
    if (!info || bytes<sizeof(*info) || !success(SfStats(&st,0))) return FALSE;
    *info=(PERFORMANCE_INFORMATION){.cb=sizeof(*info),.CommitTotal=st.pages-st.free,.CommitLimit=st.pages,
        .PhysicalTotal=st.pages,.PhysicalAvailable=st.free,.PageSize=4096};
    return TRUE;
}
EXPORT BOOL WINAPI GetDiskFreeSpaceExW(LPCWSTR dir,PULARGE_INTEGER avail,PULARGE_INTEGER total,PULARGE_INTEGER free) {
    SfStatsInfo st;
    if (dir && GetFileAttributesW(dir)==INVALID_FILE_ATTRIBUTES) return FALSE;
    if (!success(SfStats(&st,1))) return FALSE;
    if (avail) avail->QuadPart=st.available;
    if (total) total->QuadPart=st.disk;
    if (free) free->QuadPart=st.available;
    return TRUE;
}
EXPORT BOOL WINAPI GetVolumeInformationW(LPCWSTR root,LPWSTR name,DWORD n,LPDWORD serial,LPDWORD component,
                                          LPDWORD flags,LPWSTR fs,DWORD cap) {
    if (GetDriveTypeW(root)!=DRIVE_FIXED) return FALSE;
    if ((name && n<3) || (fs && cap<5)) { SetLastError(ERROR_MORE_DATA); return FALSE; }
    if (name) lstrcpyW(name,L"SF");
    if (fs) lstrcpyW(fs,L"ext4");
    if (serial) *serial=1;
    if (component) *component=PATH_CAP-1;
    if (flags) *flags=FILE_CASE_PRESERVED_NAMES|FILE_UNICODE_ON_DISK;
    return TRUE;
}
static const WCHAR volume[]=L"\\\\?\\Volume{00000000-0000-0000-0000-000000000001}\\";
EXPORT HANDLE WINAPI FindFirstVolumeW(LPWSTR out,DWORD cap) {
    if (!out || cap<sizeof(volume)/2) { SetLastError(ERROR_MORE_DATA); return INVALID_HANDLE_VALUE; }
    lstrcpyW(out,volume); return (HANDLE)volume;
}
EXPORT BOOL WINAPI FindNextVolumeW(HANDLE h,LPWSTR out,DWORD cap) {
    (void)out; (void)cap; SetLastError(h==volume?ERROR_NO_MORE_FILES:ERROR_INVALID_HANDLE); return FALSE;
}
EXPORT BOOL WINAPI FindVolumeClose(HANDLE h) { return h==volume; }
EXPORT BOOL WINAPI GetVolumePathNamesForVolumeNameW(LPCWSTR name,LPWSTR out,DWORD cap,PDWORD used) {
    if (CompareStringOrdinal(name,-1,volume,-1,TRUE)!=CSTR_EQUAL) return unsupported();
    if (used) *used=5;
    if (!out || cap<5) { SetLastError(ERROR_MORE_DATA); return FALSE; }
    lstrcpyW(out,L"C:\\"); out[4]=0; return TRUE;
}
EXPORT DWORD WINAPI QueryDosDeviceW(LPCWSTR name,LPWSTR out,DWORD cap) {
    static const WCHAR drives[]=L"C:\0Z:\0",path[]=L"\\Device\\HarddiskVolume2\0",linux_root[]=L"\\Device\\HarddiskVolume1\0";
    if (name && GetDriveTypeW(name)!=DRIVE_FIXED) { SetLastError(ERROR_FILE_NOT_FOUND); return 0; }
    DWORD n=(name?sizeof(path):sizeof(drives))/2;
    if (!out || cap<n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    const WCHAR *src=!name?drives:(name[0]|32)=='z'?linux_root:path;
    for (DWORD i=0;i<n;i++) out[i]=src[i];
    return n;
}
EXPORT BOOL WINAPI MoveFileExW(LPCWSTR from,LPCWSTR to,DWORD flags) {
    char src[PATH_CAP],dst[PATH_CAP];
    if (flags&~(MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH|MOVEFILE_COPY_ALLOWED)) return unsupported();
    return narrow(from,src) && narrow(to,dst) && success(SfPath(SF_MOVE,src,(ULONG_PTR)dst,flags&MOVEFILE_REPLACE_EXISTING));
}
EXPORT BOOL WINAPI CreateHardLinkW(LPCWSTR to,LPCWSTR from,LPSECURITY_ATTRIBUTES sa) {
    char src[PATH_CAP],dst[PATH_CAP];
    return !sa && narrow(from,src) && narrow(to,dst) && success(SfPath(SF_LINK,src,(ULONG_PTR)dst,0));
}
EXPORT BOOL WINAPI CopyFileExW(LPCWSTR from,LPCWSTR to,LPPROGRESS_ROUTINE cb,LPVOID data,LPBOOL cancel,DWORD flags) {
    (void)data;
    if (cb || (flags&~COPY_FILE_FAIL_IF_EXISTS)) return unsupported();
    if (cancel && *cancel) { SetLastError(ERROR_REQUEST_ABORTED); return FALSE; }
    return CopyFileW(from,to,flags&COPY_FILE_FAIL_IF_EXISTS);
}
EXPORT DWORD WINAPI GetFinalPathNameByHandleW(HANDLE h,LPWSTR dst,DWORD size,DWORD flags) {
    char path[PATH_CAP+4]="\\\\?\\";
    if ((flags&~FILE_NAME_OPENED) || !success(SfPath(SF_REALPATH,h,(ULONG_PTR)(path+4),0))) return 0;
    return copy_text(path,dst,size,TRUE);
}
EXPORT BOOL WINAPI GetFileInformationByHandleEx(HANDLE h,FILE_INFO_BY_HANDLE_CLASS cls,LPVOID data,DWORD n) {
    SfInfo f;
    if (!data || !handle_info(h,&f)) return FALSE;
    if (cls==FileStandardInfo && n>=sizeof(FILE_STANDARD_INFO)) {
        *(FILE_STANDARD_INFO *)data=(FILE_STANDARD_INFO){.AllocationSize.QuadPart=(f.bytes+4095)&~4095ull,
            .EndOfFile.QuadPart=f.bytes,.NumberOfLinks=f.links,.Directory=!!(f.attributes&16)};
    } else if (cls==FileBasicInfo && n>=sizeof(FILE_BASIC_INFO)) {
        FILE_BASIC_INFO *p=data;
        p->CreationTime.QuadPart=p->ChangeTime.QuadPart=p->LastWriteTime.QuadPart=(f.modified+11644473600ull)*10000000;
        p->LastAccessTime.QuadPart=(f.access+11644473600ull)*10000000; p->FileAttributes=f.attributes;
    } else if (cls==FileAttributeTagInfo && n>=sizeof(FILE_ATTRIBUTE_TAG_INFO)) {
        *(FILE_ATTRIBUTE_TAG_INFO *)data=(FILE_ATTRIBUTE_TAG_INFO){f.attributes,0};
    } else return unsupported();
    return TRUE;
}
EXPORT BOOL WINAPI SetFileInformationByHandle(HANDLE h,FILE_INFO_BY_HANDLE_CLASS cls,LPVOID data,DWORD n) {
    Io io;
    if (cls==FileEndOfFileInfo && n>=8) return success(NtSetInformationFile(h,&io,data,8,20));
    return unsupported();
}
EXPORT DWORD WINAPI ExpandEnvironmentStringsW(LPCWSTR src,LPWSTR out,DWORD size) {
    DWORD used=0;
    while (*src) {
        if (*src=='%') {
            WCHAR key[PATH_CAP]; unsigned i=0;
            while (src[i+1] && src[i+1]!='%' && i<PATH_CAP-1) { key[i]=src[i+1]; ++i; }
            key[i]=0;
            if (src[i+1]=='%' && i) {
                DWORD need=GetEnvironmentVariableW(key,NULL,0);
                if (need) {
                    if (out && used+need<=size) GetEnvironmentVariableW(key,out+used,size-used);
                    used+=need-1; src+=i+2; continue;
                }
            }
        }
        if (out && used<size) out[used]=*src;
        ++src; ++used;
    }
    if (out && used<size) out[used]=0;
    return used+1;
}
EXPORT BOOL WINAPI SetFileCompletionNotificationModes(HANDLE h,UCHAR modes) {
    DWORD flags;
    return !(modes&~2) && GetHandleInformation(h,&flags);
}
EXPORT BOOL WINAPI CancelIoEx(HANDLE h,LPOVERLAPPED ov) {
    Io io;
    if (!NtCancelIoFileEx(h,ov,&io)) return TRUE;
    SetLastError(ERROR_NOT_FOUND); return FALSE;
}
EXPORT BOOL WINAPI CancelSynchronousIo(HANDLE h) { (void)h; SetLastError(ERROR_NOT_FOUND); return FALSE; }
EXPORT BOOL WINAPI GetNamedPipeInfo(HANDLE h,LPDWORD flags,LPDWORD out,LPDWORD in,LPDWORD count) {
    if (GetFileType(h)!=FILE_TYPE_PIPE) return unsupported();
    if (flags) *flags=PIPE_TYPE_BYTE;
    if (out) *out=8192;
    if (in) *in=8192;
    if (count) *count=1;
    return TRUE;
}
EXPORT BOOL WINAPI ReadFileEx(HANDLE h,LPVOID data,DWORD n,LPOVERLAPPED ov,LPOVERLAPPED_COMPLETION_ROUTINE cb) {
    (void)h; (void)data; (void)n; (void)ov; (void)cb; return unsupported();
}
EXPORT BOOL WINAPI WriteFileEx(HANDLE h,LPCVOID data,DWORD n,LPOVERLAPPED ov,LPOVERLAPPED_COMPLETION_ROUTINE cb) {
    (void)h; (void)data; (void)n; (void)ov; (void)cb; return unsupported();
}
EXPORT BOOL WINAPI InitializeProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST list,DWORD count,DWORD flags,PSIZE_T size) {
    if (!size || flags || count>64) return unsupported();
    SIZE_T need=(1+3*count)*sizeof(ULONG_PTR);
    if (!list || *size<need) { *size=need; SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    *(ULONG_PTR *)list=count; return TRUE;
}
EXPORT void WINAPI DeleteProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST list) { (void)list; }
EXPORT BOOL WINAPI UpdateProcThreadAttribute(LPPROC_THREAD_ATTRIBUTE_LIST list,DWORD flags,DWORD_PTR key,PVOID v,SIZE_T size,PVOID old,PSIZE_T used) {
    (void)list; (void)flags; (void)key; (void)v; (void)size; (void)old; (void)used; return unsupported();
}
EXPORT HANDLE WINAPI CreateJobObjectW(LPSECURITY_ATTRIBUTES sa,LPCWSTR name) { (void)sa; (void)name; unsupported(); return NULL; }
EXPORT BOOL WINAPI AssignProcessToJobObject(HANDLE job,HANDLE p) { (void)job; (void)p; return unsupported(); }
EXPORT BOOL WINAPI TerminateJobObject(HANDLE job,UINT code) { (void)job; (void)code; return unsupported(); }
EXPORT BOOL WINAPI SetInformationJobObject(HANDLE j,JOBOBJECTINFOCLASS c,LPVOID p,DWORD n) {
    (void)j; (void)c; (void)p; (void)n; return unsupported();
}
EXPORT BOOL WINAPI RegisterWaitForSingleObject(PHANDLE wait,HANDLE h,WAITORTIMERCALLBACK cb,LPVOID ctx,ULONG ms,ULONG flags) {
    (void)wait; (void)h; (void)cb; (void)ctx; (void)ms; (void)flags; return unsupported();
}
EXPORT BOOL WINAPI UnregisterWaitEx(HANDLE wait,HANDLE event) { (void)wait; (void)event; return unsupported(); }
EXPORT HANDLE WINAPI CreateWaitableTimerExW(LPSECURITY_ATTRIBUTES sa,LPCWSTR name,DWORD flags,DWORD mask) {
    (void)sa; (void)name; (void)flags; (void)mask; unsupported(); return NULL;
}
EXPORT BOOL WINAPI SetWaitableTimer(HANDLE h,const LARGE_INTEGER *due,LONG period,PTIMERAPCROUTINE cb,LPVOID arg,BOOL resume) {
    (void)h; (void)due; (void)period; (void)cb; (void)arg; (void)resume; return unsupported();
}
EXPORT BOOL WINAPI GetProcessIoCounters(HANDLE h,PIO_COUNTERS info) { (void)h; (void)info; return unsupported(); }
EXPORT BOOL WINAPI GetSystemTimes(LPFILETIME idle,LPFILETIME sys,LPFILETIME user) {
    (void)idle; (void)sys; (void)user; return unsupported();
}
EXPORT HANDLE WINAPI CreateToolhelp32Snapshot(DWORD flags,DWORD pid) {
    (void)pid;
    if (!(flags&TH32CS_SNAPPROCESS)) { unsupported(); return INVALID_HANDLE_VALUE; }
    return CreateFileA("Z:/proc/tasks",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
}
EXPORT BOOL WINAPI Process32NextW(HANDLE h,LPPROCESSENTRY32W out) {
    char line[PATH_CAP+16]; DWORD n=0,used;
    if (!out || out->dwSize<sizeof(*out)) return unsupported();
    while (n<sizeof(line)-1 && ReadFile(h,line+n,1,&used,NULL) && used && line[n]!='\n') n++;
    if (!n) { SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
    line[n]=0;
    char *p=line; DWORD id=0;
    while (*p>='0' && *p<='9') id=id*10+*p++-'0';
    if (*p==' ') ++p;
    for (char *q=p;*q;q++) if (*q=='/') p=q+1;
    *out=(PROCESSENTRY32W){.dwSize=sizeof(*out),.th32ProcessID=id,.cntThreads=1};
    copy_text(p,out->szExeFile,MAX_PATH,TRUE); return TRUE;
}
EXPORT BOOL WINAPI Process32FirstW(HANDLE h,LPPROCESSENTRY32W out) {
    return SetFilePointer(h,0,NULL,FILE_BEGIN)!=INVALID_SET_FILE_POINTER && Process32NextW(h,out);
}
