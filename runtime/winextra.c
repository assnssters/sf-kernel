#include "win.h"
#include <tlhelp32.h>
#include <psapi.h>

IMPORT LONG SfStats(void *,ULONG_PTR);
IMPORT LONG SfSnapshot(ULONG_PTR,ULONG_PTR,void *);
IMPORT LONG NtQueryInformationProcess(HANDLE,DWORD,void *,DWORD,DWORD *);
IMPORT LONG NtCancelIoFileEx(HANDLE,void *,Io *);
IMPORT LONG NtQueryDirectoryFile(HANDLE,HANDLE,void *,void *,Io *,void *,DWORD,DWORD,BOOLEAN,void *,BOOLEAN);

static BOOL unsupported(void) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
EXPORT DWORD WINAPI GetProcessId(HANDLE h) {
    ULONG_PTR info[6];
    return success(NtQueryInformationProcess(h,0,info,sizeof(info),NULL))?info[4]:0;
}
EXPORT BOOL WINAPI ProcessIdToSessionId(DWORD pid,DWORD *id) {
    if (!id) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    HANDLE h=pid==GetCurrentProcessId()?GetCurrentProcess():OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!h) return FALSE;
    LONG rc=NtQueryInformationProcess(h,24,id,sizeof(*id),NULL);
    if (h!=GetCurrentProcess()) CloseHandle(h);
    return success(rc);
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
EXPORT HRESULT WINAPI SetThreadDescription(HANDLE thread,PCWSTR description) {
    if (!thread || !description) return E_INVALIDARG;
    return S_OK;
}
EXPORT BOOL WINAPI SwitchToThread(void) { Sleep(0); return TRUE; }
EXPORT DWORD WINAPI SleepEx(DWORD ms,BOOL alertable) { (void)alertable; Sleep(ms); return 0; }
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
        if (!VirtualQuery(p,&m,sizeof(m)) || m.State!=MEM_COMMIT || m.Protect==PAGE_NOACCESS) {
            SetLastError(ERROR_PARTIAL_COPY); return FALSE;
        }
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
        .PhysicalTotal=st.pages,.PhysicalAvailable=st.free,.PageSize=4096,
        .ProcessCount=st.processes,.ThreadCount=st.threads,.HandleCount=st.handles};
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
EXPORT BOOL WINAPI SetVolumeLabelW(LPCWSTR root,LPCWSTR label) {
    (void)label;
    /* The C: and Z: mappings have a fixed label, independent of the boot medium. */
    SetLastError(GetDriveTypeW(root)==DRIVE_FIXED?ERROR_NOT_SUPPORTED:ERROR_INVALID_DRIVE);
    return FALSE;
}
static const WCHAR volume[]=L"\\\\?\\" SF_VOLUME L"\\";
EXPORT UINT WINAPI GetDriveTypeW(LPCWSTR root) {
    if (!root || !*root) return DRIVE_FIXED;
    if (CompareStringOrdinal(root,-1,volume,-1,TRUE)==CSTR_EQUAL) return DRIVE_FIXED;
    if ((root[0]|32)!='c' && (root[0]|32)!='z') return DRIVE_NO_ROOT_DIR;
    return root[1]==':'?DRIVE_FIXED:DRIVE_NO_ROOT_DIR;
}
EXPORT HANDLE WINAPI FindFirstVolumeW(LPWSTR out,DWORD cap) {
    if (!out || cap<sizeof(volume)/2) { SetLastError(ERROR_MORE_DATA); return INVALID_HANDLE_VALUE; }
    lstrcpyW(out,volume); return (HANDLE)volume;
}
EXPORT BOOL WINAPI FindNextVolumeW(HANDLE h,LPWSTR out,DWORD cap) {
    (void)out; (void)cap; SetLastError(h==volume?ERROR_NO_MORE_FILES:ERROR_INVALID_HANDLE); return FALSE;
}
EXPORT BOOL WINAPI FindVolumeClose(HANDLE h) { return h==volume; }
EXPORT DWORD WINAPI GetLogicalDriveStringsW(DWORD cap,LPWSTR out) {
    static const WCHAR drives[]=L"C:\\\0Z:\\\0";
    DWORD n=sizeof(drives)/sizeof(WCHAR);
    if (!out || cap<n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return n; }
    for (DWORD i=0;i<n;i++) out[i]=drives[i];
    return n-1;
}
EXPORT DWORD WINAPI GetLogicalDriveStringsA(DWORD cap,LPSTR out) {
    static const char drives[]="C:\\\0Z:\\\0";
    DWORD n=sizeof(drives);
    if (!out || cap<n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return n; }
    for (DWORD i=0;i<n;i++) out[i]=drives[i];
    return n-1;
}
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
EXPORT BOOLEAN WINAPI CreateSymbolicLinkA(LPCSTR link,LPCSTR target,DWORD flags) {
    if (flags&~(SYMBOLIC_LINK_FLAG_DIRECTORY|SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    return success(SfPath(SF_SYMLINK,link,(ULONG_PTR)target,flags));
}
EXPORT BOOLEAN WINAPI CreateSymbolicLinkW(LPCWSTR link,LPCWSTR target,DWORD flags) {
    char src[PATH_CAP],dst[PATH_CAP];
    return narrow(link,src) && narrow(target,dst) && CreateSymbolicLinkA(src,dst,flags);
}
static DWORD final_path(HANDLE h,void *dst,DWORD size,DWORD flags,BOOL wide) {
    char path[PATH_CAP];
    DWORD volume_type=flags&~FILE_NAME_OPENED;
    if (volume_type!=VOLUME_NAME_DOS && volume_type!=VOLUME_NAME_GUID &&
        volume_type!=VOLUME_NAME_NT && volume_type!=VOLUME_NAME_NONE) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    if (!success(SfPath(SF_REALPATH,h,(ULONG_PTR)path,0))) return 0;
    const char *prefix="\\\\?\\",*suffix=path+2;
    if (volume_type==VOLUME_NAME_NONE) return copy_text(suffix,dst,size,wide);
    if (volume_type==VOLUME_NAME_GUID) {
        if (path[0]!='C') { SetLastError(ERROR_PATH_NOT_FOUND); return 0; }
        prefix="\\\\?\\" SF_VOLUME;
    } else if (volume_type==VOLUME_NAME_NT) {
        prefix=path[0]=='C'?"\\Device\\HarddiskVolume2":"\\Device\\HarddiskVolume1";
    } else {
        suffix=path;
    }
    char name[PATH_CAP+sizeof("\\\\?\\" SF_VOLUME)];
    DWORD n=copy_text(prefix,name,sizeof(name),FALSE);
    copy_text(suffix,name+n,sizeof(name)-n,FALSE);
    return copy_text(name,dst,size,wide);
}
EXPORT DWORD WINAPI GetFinalPathNameByHandleW(HANDLE h,LPWSTR dst,DWORD size,DWORD flags) {
    return final_path(h,dst,size,flags,TRUE);
}
EXPORT DWORD WINAPI GetFinalPathNameByHandleA(HANDLE h,LPSTR dst,DWORD size,DWORD flags) {
    return final_path(h,dst,size,flags,FALSE);
}
EXPORT BOOL WINAPI GetFileInformationByHandleEx(HANDLE h,FILE_INFO_BY_HANDLE_CLASS cls,LPVOID data,DWORD n) {
    Io io;
    if (!data) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (cls==FileStandardInfo) return success(NtQueryInformationFile(h,&io,data,n,5));
    if (cls==FileIdBothDirectoryInfo || cls==FileIdBothDirectoryRestartInfo ||
        cls==FileFullDirectoryInfo || cls==FileFullDirectoryRestartInfo) {
        BOOL full=cls==FileFullDirectoryInfo || cls==FileFullDirectoryRestartInfo;
        BOOLEAN restart=cls==FileIdBothDirectoryRestartInfo || cls==FileFullDirectoryRestartInfo;
        return success(NtQueryDirectoryFile(h,NULL,NULL,NULL,&io,data,n,full?2:37,FALSE,NULL,restart));
    }
    SfInfo f;
    if (!handle_info(h,&f)) return FALSE;
    if (cls==FileBasicInfo && n>=sizeof(FILE_BASIC_INFO)) {
        FILE_BASIC_INFO *p=data;
        p->CreationTime.QuadPart=p->ChangeTime.QuadPart=p->LastWriteTime.QuadPart=(f.modified+11644473600ull)*10000000;
        p->LastAccessTime.QuadPart=(f.access+11644473600ull)*10000000; p->FileAttributes=f.attributes;
    } else if (cls==FileAttributeTagInfo && n>=sizeof(FILE_ATTRIBUTE_TAG_INFO)) {
        DWORD tag=f.attributes&FILE_ATTRIBUTE_REPARSE_POINT?IO_REPARSE_TAG_SYMLINK:0;
        *(FILE_ATTRIBUTE_TAG_INFO *)data=(FILE_ATTRIBUTE_TAG_INFO){f.attributes,tag};
    } else return unsupported();
    return TRUE;
}
EXPORT BOOL WINAPI SetFileInformationByHandle(HANDLE h,FILE_INFO_BY_HANDLE_CLASS cls,LPVOID data,DWORD n) {
    Io io;
    if (cls==FileEndOfFileInfo) return success(NtSetInformationFile(h,&io,data,n,20));
    if (cls==FileDispositionInfo || cls==FileDispositionInfoEx)
        return success(NtSetInformationFile(h,&io,data,n,cls==FileDispositionInfo?13:64));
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
EXPORT BOOL WINAPI GetProcessIoCounters(HANDLE h,PIO_COUNTERS info) {
    return success(NtQueryInformationProcess(h,2,info,sizeof(*info),NULL));
}
EXPORT BOOL WINAPI GetProcessHandleCount(HANDLE h,PDWORD count) {
    return success(NtQueryInformationProcess(h,20,count,sizeof(*count),NULL));
}
EXPORT BOOL WINAPI K32GetProcessMemoryInfo(HANDLE h,PPROCESS_MEMORY_COUNTERS out,DWORD n) {
    if (!out || n<sizeof(*out)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    SfVmCounters m;
    if (!success(NtQueryInformationProcess(h,3,&m,sizeof(m),NULL))) return FALSE;
    DWORD size=n>=sizeof(PROCESS_MEMORY_COUNTERS_EX)?sizeof(PROCESS_MEMORY_COUNTERS_EX):sizeof(*out);
    *out=(PROCESS_MEMORY_COUNTERS){.cb=size,.PageFaultCount=m.faults,.PeakWorkingSetSize=m.peak_working,
        .WorkingSetSize=m.working,.PagefileUsage=m.commit,.PeakPagefileUsage=m.peak_commit};
    if (size>sizeof(*out)) ((PROCESS_MEMORY_COUNTERS_EX *)out)->PrivateUsage=m.private_bytes;
    return TRUE;
}
static BOOL image_name(HANDLE h,DWORD flags,void *out,PDWORD n,BOOL wide) {
    if (flags) return unsupported();
    if (!out || !n) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    char path[PATH_CAP];
    if (!success(NtQueryInformationProcess(h,0x5346,path,sizeof(path),NULL))) return FALSE;
    DWORD size=copy_text(path,out,*n,wide);
    if (size>=*n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    *n=size; return TRUE;
}
EXPORT BOOL WINAPI QueryFullProcessImageNameW(HANDLE h,DWORD flags,LPWSTR out,PDWORD n) {
    return image_name(h,flags,out,n,TRUE);
}
EXPORT BOOL WINAPI QueryFullProcessImageNameA(HANDLE h,DWORD flags,LPSTR out,PDWORD n) {
    return image_name(h,flags,out,n,FALSE);
}
EXPORT DWORD WINAPI K32GetModuleFileNameExW(HANDLE h,HMODULE m,LPWSTR out,DWORD n) {
    if (m) {
        if (GetProcessId(h)!=GetCurrentProcessId()) { SetLastError(ERROR_ACCESS_DENIED); return 0; }
        return GetModuleFileNameW(m,out,n);
    }
    return QueryFullProcessImageNameW(h,0,out,&n)?n:0;
}
EXPORT BOOL WINAPI GetSystemTimes(LPFILETIME idle,LPFILETIME sys,LPFILETIME user) {
    FILETIME times[3];
    if (!success(SfStats(times,3))) return FALSE;
    if (idle) *idle=times[0];
    if (sys) *sys=times[1];
    if (user) *user=times[2];
    return TRUE;
}
EXPORT HANDLE WINAPI CreateToolhelp32Snapshot(DWORD flags,DWORD pid) {
    (void)pid;
    HANDLE h;
    return success(SfSnapshot(SF_SNAP_CREATE,flags,&h))?h:INVALID_HANDLE_VALUE;
}
static BOOL snapshot_entry(HANDLE h,unsigned op,void *entry,const DWORD *size,DWORD expected) {
    if (!size || *size<expected) { SetLastError(ERROR_BAD_LENGTH); return FALSE; }
    LONG rc=SfSnapshot(op,(ULONG_PTR)h,entry);
    if ((DWORD)rc==0x8000001a) { SetLastError(ERROR_NO_MORE_FILES); return FALSE; }
    return success(rc);
}
static BOOL process_entry(HANDLE h,unsigned op,void *out,BOOL wide) {
    SfProcessEntry e;
    DWORD size=wide?sizeof(PROCESSENTRY32W):sizeof(PROCESSENTRY32);
    if (!snapshot_entry(h,op,&e,out,size)) return FALSE;
    if (wide) {
        PROCESSENTRY32W *p=out;
        *p=(PROCESSENTRY32W){.dwSize=size,.th32ProcessID=e.pid,.th32ParentProcessID=e.parent,.cntThreads=e.threads,.pcPriClassBase=8};
        copy_text(e.name,p->szExeFile,MAX_PATH,TRUE);
    } else {
        PROCESSENTRY32 *p=out;
        *p=(PROCESSENTRY32){.dwSize=size,.th32ProcessID=e.pid,.th32ParentProcessID=e.parent,.cntThreads=e.threads,.pcPriClassBase=8};
        copy_text(e.name,p->szExeFile,MAX_PATH,FALSE);
    }
    return TRUE;
}
EXPORT BOOL WINAPI Process32FirstW(HANDLE h,LPPROCESSENTRY32W p) { return process_entry(h,SF_PROCESS_FIRST,p,TRUE); }
EXPORT BOOL WINAPI Process32NextW(HANDLE h,LPPROCESSENTRY32W p) { return process_entry(h,SF_PROCESS_NEXT,p,TRUE); }
EXPORT BOOL WINAPI Process32First(HANDLE h,LPPROCESSENTRY32 p) { return process_entry(h,SF_PROCESS_FIRST,p,FALSE); }
EXPORT BOOL WINAPI Process32Next(HANDLE h,LPPROCESSENTRY32 p) { return process_entry(h,SF_PROCESS_NEXT,p,FALSE); }
static BOOL thread_entry(HANDLE h,unsigned op,LPTHREADENTRY32 p) {
    SfThreadEntry e;
    if (!snapshot_entry(h,op,&e,(DWORD *)p,sizeof(*p))) return FALSE;
    *p=(THREADENTRY32){.dwSize=sizeof(*p),.th32ThreadID=e.tid,.th32OwnerProcessID=e.pid,.tpBasePri=8};
    return TRUE;
}
EXPORT BOOL WINAPI Thread32First(HANDLE h,LPTHREADENTRY32 p) { return thread_entry(h,SF_THREAD_FIRST,p); }
EXPORT BOOL WINAPI Thread32Next(HANDLE h,LPTHREADENTRY32 p) { return thread_entry(h,SF_THREAD_NEXT,p); }
