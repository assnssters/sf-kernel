#include "win.h"

IMPORT LONG SfPipe(HANDLE,void *,DWORD,DWORD *);
IMPORT LONG SfRangeLock(HANDLE,ULONGLONG,ULONGLONG,ULONG_PTR);
IMPORT LONG SfHandleFlags(HANDLE,DWORD,DWORD,DWORD *);

EXPORT BOOL WINAPI GetHandleInformation(HANDLE h,LPDWORD flags) {
    if (!flags) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return success(SfHandleFlags(h,0,0,flags));
}
EXPORT BOOL WINAPI SetHandleInformation(HANDLE h,DWORD mask,DWORD flags) {
    return success(SfHandleFlags(h,mask,flags,NULL));
}

EXPORT BOOL WINAPI CreatePipe(PHANDLE reader,PHANDLE writer,LPSECURITY_ATTRIBUTES sa,DWORD size) {
    (void)size;
    if (!reader || !writer || (sa && sa->lpSecurityDescriptor)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    int fd[2];
    if (!success(SfPipe(NULL,fd,0,NULL))) return FALSE;
    *reader=(HANDLE)(ULONG_PTR)((fd[0]+1)*4); *writer=(HANDLE)(ULONG_PTR)((fd[1]+1)*4);
    if (sa && sa->bInheritHandle && (!SetHandleInformation(*reader,1,1) || !SetHandleInformation(*writer,1,1))) {
        CloseHandle(*reader); CloseHandle(*writer); return FALSE;
    }
    return TRUE;
}
EXPORT BOOL WINAPI PeekNamedPipe(HANDLE h,LPVOID buf,DWORD size,LPDWORD read,LPDWORD available,LPDWORD left) {
    DWORD n;
    if (!h || !success(SfPipe(h,buf,buf?size:0,&n))) return FALSE;
    if (read) *read=buf?(size<n?size:n):0;
    if (available) *available=n;
    if (left) *left=0;
    return TRUE;
}
EXPORT BOOL WINAPI GetOverlappedResult(HANDLE h,LPOVERLAPPED ov,LPDWORD bytes,BOOL wait) {
    if (!ov || !bytes) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (ov->Internal==STATUS_PENDING && wait && WaitForSingleObject(ov->hEvent?ov->hEvent:h,INFINITE)) return FALSE;
    if (ov->Internal==STATUS_PENDING) { SetLastError(ERROR_IO_INCOMPLETE); return FALSE; }
    *bytes=ov->InternalHigh;
    if (ov->Internal==0xc0000011) { SetLastError(ERROR_HANDLE_EOF); return FALSE; }
    return success(ov->Internal);
}
EXPORT BOOL WINAPI ReadDirectoryChangesW(HANDLE directory,LPVOID buffer,DWORD length,BOOL subtree,
        DWORD filter,LPDWORD returned,LPOVERLAPPED overlapped,LPOVERLAPPED_COMPLETION_ROUTINE completion) {
    (void)directory; (void)buffer; (void)length; (void)subtree;
    (void)filter; (void)returned; (void)overlapped; (void)completion;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
static BOOL lock_range(HANDLE h,DWORD reserved,DWORD low,DWORD high,OVERLAPPED *ov,unsigned mode,BOOL nowait) {
    if (reserved || !ov) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ULONGLONG offset=((ULONGLONG)ov->OffsetHigh<<32)|ov->Offset;
    LONG rc;
    do {
        rc=SfRangeLock(h,offset,((ULONGLONG)high<<32)|low,mode);
        if ((DWORD)rc!=0xc0000055 || nowait) break;
        Sleep(1);
    } while (TRUE);
    ov->Internal=(DWORD)rc; ov->InternalHigh=0;
    if (ov->hEvent) SetEvent(ov->hEvent);
    return success(rc);
}
EXPORT BOOL WINAPI LockFileEx(HANDLE h,DWORD flags,DWORD reserved,DWORD low,DWORD high,LPOVERLAPPED ov) {
    return lock_range(h,reserved,low,high,ov,flags&LOCKFILE_EXCLUSIVE_LOCK?2:1,flags&LOCKFILE_FAIL_IMMEDIATELY);
}
EXPORT BOOL WINAPI UnlockFileEx(HANDLE h,DWORD reserved,DWORD low,DWORD high,LPOVERLAPPED ov) {
    return lock_range(h,reserved,low,high,ov,0,TRUE);
}
EXPORT BOOL WINAPI LockFile(HANDLE h,DWORD lo,DWORD hi,DWORD len,DWORD high) {
    OVERLAPPED ov={.Offset=lo,.OffsetHigh=hi}; return lock_range(h,0,len,high,&ov,2,TRUE);
}
EXPORT BOOL WINAPI UnlockFile(HANDLE h,DWORD lo,DWORD hi,DWORD len,DWORD high) {
    OVERLAPPED ov={.Offset=lo,.OffsetHigh=hi}; return lock_range(h,0,len,high,&ov,0,TRUE);
}
EXPORT BOOL WINAPI AreFileApisANSI(void) { return TRUE; }
static ULONGLONG seconds(const FILETIME *time,DWORD fallback) {
    if (!time) return fallback;
    ULONGLONG t=((ULONGLONG)time->dwHighDateTime<<32)|time->dwLowDateTime;
    return !t || t==~0ull?fallback:t/10000000-11644473600ull;
}
EXPORT BOOL WINAPI SetFileTime(HANDLE h,const FILETIME *created,const FILETIME *access,const FILETIME *write) {
    SfInfo f; Io io;
    if (!handle_info(h,&f)) return FALSE;
    if (created && seconds(created,f.modified)!=f.modified) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    ULONGLONG dates[]={seconds(access,f.access),seconds(write,f.modified)};
    if (dates[0]>MAXDWORD || dates[1]>MAXDWORD) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return success(NtSetInformationFile(h,&io,dates,sizeof(dates),0x5347));
}

EXPORT DWORD WINAPI GetFileType(HANDLE h) {
    SfInfo info;
    return handle_info(h,&info)?info.type:FILE_TYPE_UNKNOWN;
}
EXPORT BOOL WINAPI GetFileSizeEx(HANDLE h,PLARGE_INTEGER size) {
    SfInfo info;
    if (!size || !handle_info(h,&info) || info.type!=FILE_TYPE_DISK) return FALSE;
    size->QuadPart=info.bytes; return TRUE;
}
EXPORT DWORD WINAPI GetFileSize(HANDLE h,LPDWORD high) {
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h,&size)) return INVALID_FILE_SIZE;
    if (high) *high=size.HighPart;
    return size.LowPart;
}
EXPORT BOOL WINAPI GetFileInformationByHandle(HANDLE h,LPBY_HANDLE_FILE_INFORMATION data) {
    SfInfo info;
    if (!data || !handle_info(h,&info)) return FALSE;
    *data=(BY_HANDLE_FILE_INFORMATION){info.attributes,filetime(info.modified),filetime(info.access),
        filetime(info.modified),1,info.bytes>>32,info.bytes,info.links,0,info.inode};
    return TRUE;
}
EXPORT BOOL WINAPI GetFileTime(HANDLE h,LPFILETIME created,LPFILETIME accessed,LPFILETIME modified) {
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h,&info)) return FALSE;
    if (created) *created=info.ftCreationTime;
    if (accessed) *accessed=info.ftLastAccessTime;
    if (modified) *modified=info.ftLastWriteTime;
    return TRUE;
}
EXPORT BOOL WINAPI SetFilePointerEx(HANDLE h,LARGE_INTEGER delta,PLARGE_INTEGER position,DWORD method) {
    SfInfo info; Io io;
    if (!handle_info(h,&info) || info.type!=FILE_TYPE_DISK || method>FILE_END) return FALSE;
    ULONGLONG base=method==FILE_END?info.bytes:method==FILE_CURRENT?info.position:0;
    LARGE_INTEGER target={.QuadPart=base+delta.QuadPart};
    if (target.QuadPart<0) { SetLastError(ERROR_NEGATIVE_SEEK); return FALSE; }
    if (!success(NtSetInformationFile(h,&io,&target,8,14))) return FALSE;
    if (position) *position=target;
    return TRUE;
}
EXPORT DWORD WINAPI SetFilePointer(HANDLE h,LONG delta,PLONG high,DWORD method) {
    LARGE_INTEGER offset={.QuadPart=delta};
    if (high) offset.HighPart=*high;
    if (!SetFilePointerEx(h,offset,&offset,method)) return INVALID_SET_FILE_POINTER;
    if (high) *high=offset.HighPart;
    SetLastError(0); return offset.LowPart;
}
EXPORT BOOL WINAPI SetEndOfFile(HANDLE h) {
    Io io; SfInfo info;
    return handle_info(h,&info) && success(NtSetInformationFile(h,&io,&info.position,8,20));
}
EXPORT BOOL WINAPI FlushFileBuffers(HANDLE h) { Io io; return success(NtFlushBuffersFile(h,&io)); }
EXPORT BOOL WINAPI DeviceIoControl(HANDLE h,DWORD code,LPVOID in,DWORD ilen,LPVOID out,DWORD olen,
                                   LPDWORD count,LPOVERLAPPED async) {
    Io io={0};
    if (async) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    LONG rc=NtDeviceIoControlFile(h,NULL,NULL,NULL,&io,code,in,ilen,out,olen);
    if (count) *count=io.count;
    return success(rc);
}
static BOOL attributes(LPCSTR path,SfInfo *info) {
    return success(SfPath(SF_INFO,path,(ULONG_PTR)info,0));
}
EXPORT DWORD WINAPI GetFileAttributesA(LPCSTR path) {
    SfInfo info;
    return attributes(path,&info)?info.attributes:INVALID_FILE_ATTRIBUTES;
}
EXPORT DWORD WINAPI GetFileAttributesW(LPCWSTR path) {
    char name[PATH_CAP];
    return narrow(path,name)?GetFileAttributesA(name):INVALID_FILE_ATTRIBUTES;
}
EXPORT BOOL WINAPI GetFileAttributesExA(LPCSTR path,GET_FILEEX_INFO_LEVELS level,LPVOID data) {
    SfInfo info;
    if (level!=GetFileExInfoStandard || !data || !attributes(path,&info)) return FALSE;
    *(WIN32_FILE_ATTRIBUTE_DATA *)data=(WIN32_FILE_ATTRIBUTE_DATA){info.attributes,filetime(info.modified),
        filetime(info.access),filetime(info.modified),info.bytes>>32,info.bytes};
    return TRUE;
}
EXPORT BOOL WINAPI GetFileAttributesExW(LPCWSTR path,GET_FILEEX_INFO_LEVELS level,LPVOID data) {
    char name[PATH_CAP];
    return narrow(path,name) && GetFileAttributesExA(name,level,data);
}
EXPORT BOOL WINAPI SetFileAttributesA(LPCSTR path,DWORD mode) { return success(SfPath(SF_MODE,path,mode,0)); }
EXPORT BOOL WINAPI SetFileAttributesW(LPCWSTR path,DWORD mode) {
    char name[PATH_CAP]; return narrow(path,name) && SetFileAttributesA(name,mode);
}
EXPORT BOOL WINAPI CreateDirectoryA(LPCSTR path,LPSECURITY_ATTRIBUTES sa) {
    (void)sa; return success(SfPath(SF_MKDIR,path,0,0));
}
EXPORT BOOL WINAPI CreateDirectoryW(LPCWSTR path,LPSECURITY_ATTRIBUTES sa) {
    char name[PATH_CAP]; return narrow(path,name) && CreateDirectoryA(name,sa);
}
#define PATH_ACTION(fn,op) \
EXPORT BOOL WINAPI fn##A(LPCSTR path) { return success(SfPath(op,path,0,0)); } \
EXPORT BOOL WINAPI fn##W(LPCWSTR path) { char name[PATH_CAP]; return narrow(path,name) && fn##A(name); }
PATH_ACTION(RemoveDirectory,SF_RMDIR)
PATH_ACTION(DeleteFile,SF_DELETE)
PATH_ACTION(SetCurrentDirectory,SF_CHDIR)
EXPORT BOOL WINAPI MoveFileA(LPCSTR from,LPCSTR to) { return success(SfPath(SF_MOVE,from,(ULONG_PTR)to,0)); }
EXPORT BOOL WINAPI MoveFileW(LPCWSTR from,LPCWSTR to) {
    char a[PATH_CAP],b[PATH_CAP]; return narrow(from,a) && narrow(to,b) && MoveFileA(a,b);
}
EXPORT BOOL WINAPI CopyFileExA(LPCSTR src,LPCSTR dest,LPPROGRESS_ROUTINE cb,LPVOID data,LPBOOL cancel,DWORD flags) {
    if (flags&~COPY_FILE_FAIL_IF_EXISTS) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (cancel && *cancel) { SetLastError(ERROR_REQUEST_ABORTED); return FALSE; }
    HANDLE in=CreateFileA(src,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (in==INVALID_HANDLE_VALUE) return FALSE;
    HANDLE out=INVALID_HANDLE_VALUE;
    SfInfo src_info,dst_info;
    DWORD err=0,reason=CALLBACK_STREAM_SWITCH;
    BOOL discard=FALSE;
    const DWORD block=65536;
    BYTE *buf=NULL;
    if (!handle_info(in,&src_info)) { err=GetLastError(); goto done; }
    if (src_info.type!=FILE_TYPE_DISK || (src_info.attributes&FILE_ATTRIBUTE_DIRECTORY)) {
        err=ERROR_ACCESS_DENIED; goto done;
    }
    buf=HeapAlloc(GetProcessHeap(),0,block);
    if (!buf) { err=ERROR_NOT_ENOUGH_MEMORY; goto done; }
    /* Check identity before truncating, including alternate hard-link names. */
    out=CreateFileA(dest,GENERIC_WRITE|DELETE,0,NULL,flags&COPY_FILE_FAIL_IF_EXISTS?CREATE_NEW:OPEN_ALWAYS,0,NULL);
    if (out==INVALID_HANDLE_VALUE || !handle_info(out,&dst_info)) { err=GetLastError(); goto done; }
    if (src_info.inode==dst_info.inode) { err=ERROR_SHARING_VIOLATION; goto done; }
    if (dst_info.type!=FILE_TYPE_DISK || (dst_info.attributes&FILE_ATTRIBUTE_READONLY)) {
        err=ERROR_ACCESS_DENIED; goto done;
    }
    if (dst_info.bytes && !SetEndOfFile(out)) { err=GetLastError(); goto done; }
    LARGE_INTEGER size={.QuadPart=src_info.bytes},copied={0};
    for (;;) {
        DWORD action=cb?cb(size,copied,size,copied,1,reason,in,out,data):PROGRESS_CONTINUE;
        if (action==PROGRESS_QUIET) cb=NULL;
        if ((cancel && *(volatile BOOL *)cancel) || action==PROGRESS_STOP || action==PROGRESS_CANCEL) {
            err=ERROR_REQUEST_ABORTED; discard=action!=PROGRESS_STOP; break;
        }
        LONGLONG left=size.QuadPart-copied.QuadPart;
        if (!left) break;
        DWORD n;
        if (!ReadFile(in,buf,left<block?(DWORD)left:block,&n,NULL)) { err=GetLastError(); break; }
        if (!n) { err=ERROR_HANDLE_EOF; break; }
        for (DWORD pos=0;pos<n;) {
            DWORD w;
            if (!WriteFile(out,buf+pos,n-pos,&w,NULL)) { err=GetLastError(); goto done; }
            if (!w) { err=ERROR_WRITE_FAULT; goto done; }
            pos+=w; copied.QuadPart+=w;
        }
        reason=CALLBACK_CHUNK_FINISHED;
    }
done:
    if (discard) {
        FILE_DISPOSITION_INFO remove={TRUE};
        SetFileInformationByHandle(out,FileDispositionInfo,&remove,sizeof(remove));
    }
    if (buf) HeapFree(GetProcessHeap(),0,buf);
    CloseHandle(in);
    if (out!=INVALID_HANDLE_VALUE) CloseHandle(out);
    if (err) SetLastError(err);
    return !err;
}
EXPORT BOOL WINAPI CopyFileExW(LPCWSTR from,LPCWSTR to,LPPROGRESS_ROUTINE cb,LPVOID data,LPBOOL cancel,DWORD flags) {
    char a[PATH_CAP],b[PATH_CAP];
    return narrow(from,a) && narrow(to,b) && CopyFileExA(a,b,cb,data,cancel,flags);
}
EXPORT BOOL WINAPI CopyFileA(LPCSTR src,LPCSTR dest,BOOL exclusive) {
    return CopyFileExA(src,dest,NULL,NULL,NULL,exclusive?COPY_FILE_FAIL_IF_EXISTS:0);
}
EXPORT BOOL WINAPI CopyFileW(LPCWSTR from,LPCWSTR to,BOOL exclusive) {
    return CopyFileExW(from,to,NULL,NULL,NULL,exclusive?COPY_FILE_FAIL_IF_EXISTS:0);
}
static DWORD path_text(unsigned op,LPCSTR src,void *out,DWORD count,BOOL wide) {
    char name[PATH_CAP];
    if (!success(SfPath(op,src,(ULONG_PTR)name,0))) return 0;
    return copy_text(name,out,count,wide);
}
EXPORT DWORD WINAPI GetCurrentDirectoryA(DWORD n,LPSTR s) { return path_text(SF_CWD,NULL,s,n,FALSE); }
EXPORT DWORD WINAPI GetCurrentDirectoryW(DWORD n,LPWSTR s) { return path_text(SF_CWD,NULL,s,n,TRUE); }
EXPORT DWORD WINAPI GetFullPathNameA(LPCSTR file,DWORD n,LPSTR s,LPSTR *part) {
    DWORD len=path_text(SF_FULL,file,s,n,FALSE);
    if (part && len && len<n) {
        *part=NULL;
        for (char *p=s;*p;p++) if (*p=='\\') *part=p[1]?p+1:NULL;
    }
    return len;
}
EXPORT DWORD WINAPI GetFullPathNameW(LPCWSTR file,DWORD n,LPWSTR s,LPWSTR *part) {
    char name[PATH_CAP];
    if (!narrow(file,name)) return 0;
    DWORD len=path_text(SF_FULL,name,s,n,TRUE);
    if (part && len && len<n) {
        *part=NULL;
        for (WCHAR *p=s;*p;p++) if (*p=='\\') *part=p[1]?p+1:NULL;
    }
    return len;
}
EXPORT DWORD WINAPI GetShortPathNameW(LPCWSTR file,LPWSTR out,DWORD cap) {
    /* The SF volume has no separate 8.3 aliases. Preserve the input spelling. */
    if (GetFileAttributesW(file)==INVALID_FILE_ATTRIBUTES) return 0;
    DWORD len=lstrlenW(file);
    if (!out || cap<=len) return len+1;
    if (out!=file) lstrcpyW(out,file);
    return len;
}
#define SYS_DIR(fn,path) \
EXPORT UINT WINAPI fn##A(LPSTR out,UINT n) { return copy_text(path,out,n,FALSE); } \
EXPORT UINT WINAPI fn##W(LPWSTR out,UINT n) { return copy_text(path,out,n,TRUE); }
SYS_DIR(GetWindowsDirectory,"C:\\Windows")
SYS_DIR(GetSystemWindowsDirectory,"C:\\Windows")
SYS_DIR(GetSystemDirectory,"C:\\Windows\\System32")
static DWORD temp_path(DWORD n,void *out,BOOL wide) {
    static const char *keys[]={"TMP","TEMP","USERPROFILE"};
    char path[PATH_CAP+1];
    for (unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++) {
        DWORD len=GetEnvironmentVariableA(keys[i],path,PATH_CAP);
        if (!len) continue;
        if (len>=PATH_CAP) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return 0; }
        for (DWORD j=0;j<len;j++) if (path[j]=='/') path[j]='\\';
        if (path[len-1]!='\\') { path[len++]='\\'; path[len]=0; }
        return copy_text(path,out,n,wide);
    }
    return copy_text("C:\\Windows\\",out,n,wide);
}
EXPORT DWORD WINAPI GetTempPathA(DWORD n,LPSTR out) { return temp_path(n,out,FALSE); }
EXPORT DWORD WINAPI GetTempPathW(DWORD n,LPWSTR out) { return temp_path(n,out,TRUE); }
EXPORT UINT WINAPI GetTempFileNameW(LPCWSTR dir,LPCWSTR prefix,UINT unique,LPWSTR out) {
    if (!dir || !*dir || !out) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    int len=lstrlenW(dir);
    if (len>MAX_PATH-14) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return 0; }
    lstrcpyW(out,dir);
    if (out[len-1]!='\\' && out[len-1]!='/') out[len++]='\\';
    for (int i=0;prefix && i<3 && prefix[i];i++) out[len++]=prefix[i];
    unsigned id=unique?unique:GetTickCount();
    for (int attempt=0;attempt<65536;attempt++,id++) {
        id&=0xffff;
        if (!id && !unique) continue;
        int n=len;
        for (int i=12;i>=0;i-=4) if (id>>i || !i) out[n++]=L"0123456789ABCDEF"[(id>>i)&15];
        lstrcpyW(out+n,L".tmp");
        if (unique) return unique;
        HANDLE h=CreateFileW(out,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
        if (h!=INVALID_HANDLE_VALUE) { CloseHandle(h); return id; }
        if (GetLastError()!=ERROR_FILE_EXISTS && GetLastError()!=ERROR_ALREADY_EXISTS) break;
    }
    return 0;
}
EXPORT DWORD WINAPI GetTempPath2A(DWORD n,LPSTR out) { return GetTempPathA(n,out); }
EXPORT DWORD WINAPI GetTempPath2W(DWORD n,LPWSTR out) { return GetTempPathW(n,out); }
EXPORT DWORD WINAPI GetLogicalDrives(void) { return (1u<<2)|(1u<<25); }

typedef struct { HANDLE handle; SfDir dir; char base[PATH_CAP],pattern[PATH_CAP]; } Search;
static Search searches[16];
static int lower(int c) { return c>='A' && c<='Z'?c+32:c; }
static BOOL matches(const char *s,const char *pattern) {
    const char *retry=NULL,*star=NULL;
    while (*s) {
        if (*pattern=='*') { star=++pattern; retry=s; }
        else if (*pattern=='?' || lower(*pattern)==lower(*s)) { s++; pattern++; }
        else if (star) { s=++retry; pattern=star; }
        else return FALSE;
    }
    while (*pattern=='*') pattern++;
    return !*pattern;
}
static Search *find_search(HANDLE h) {
    for (unsigned i=0;i<16;i++) if (h==searches+i && searches[i].handle) return searches+i;
    SetLastError(ERROR_INVALID_HANDLE); return NULL;
}
EXPORT BOOL WINAPI FindClose(HANDLE h) {
    Search *s=find_search(h);
    if (!s) return FALSE;
    BOOL ok=CloseHandle(s->handle); s->handle=NULL; return ok;
}
EXPORT BOOL WINAPI FindNextFileA(HANDLE h,LPWIN32_FIND_DATAA data) {
    Search *s=find_search(h);
    if (!s || !data) return FALSE;
    while (!SfDirectory(s->handle,&s->dir)) {
        if (!matches(s->dir.name,s->pattern)) continue;
        char path[PATH_CAP]; unsigned n=length(s->base);
        if (n+length(s->dir.name)>=PATH_CAP) continue;
        copy_text(s->base,path,sizeof(path),FALSE);
        copy_text(s->dir.name,path+n,sizeof(path)-n,FALSE);
        WIN32_FILE_ATTRIBUTE_DATA f;
        if (!GetFileAttributesExA(path,GetFileExInfoStandard,&f)) continue;
        *data=(WIN32_FIND_DATAA){.dwFileAttributes=f.dwFileAttributes,.ftCreationTime=f.ftCreationTime,
            .ftLastAccessTime=f.ftLastAccessTime,.ftLastWriteTime=f.ftLastWriteTime,
            .nFileSizeHigh=f.nFileSizeHigh,.nFileSizeLow=f.nFileSizeLow};
        if (f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) data->dwReserved0=IO_REPARSE_TAG_SYMLINK;
        copy_text(s->dir.name,data->cFileName,MAX_PATH,FALSE);
        return TRUE;
    }
    SetLastError(ERROR_NO_MORE_FILES); return FALSE;
}
EXPORT HANDLE WINAPI FindFirstFileA(LPCSTR path,LPWIN32_FIND_DATAA data) {
    Search *s=searches;
    while (s<searches+16 && s->handle) s++;
    if (s==searches+16 || !path || length(path)>=PATH_CAP) return INVALID_HANDLE_VALUE;
    *s=(Search){0};
    unsigned n=length(path);
    while (n && path[n-1]!='/' && path[n-1]!='\\') --n;
    for (unsigned i=0;i<n;i++) s->base[i]=path[i];
    copy_text(path+n,s->pattern,PATH_CAP,FALSE);
    if (s->pattern[0]=='*' && s->pattern[1]=='.' && s->pattern[2]=='*' && !s->pattern[3]) s->pattern[1]=0;
    HANDLE dir=CreateFileA(n?s->base:".",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
    if (dir==INVALID_HANDLE_VALUE) return dir;
    s->handle=dir;
    if (FindNextFileA(s,data)) return s;
    FindClose(s); SetLastError(ERROR_FILE_NOT_FOUND); return INVALID_HANDLE_VALUE;
}
static BOOL wide_data(WIN32_FIND_DATAA *src,WIN32_FIND_DATAW *dst) {
    *dst=(WIN32_FIND_DATAW){.dwFileAttributes=src->dwFileAttributes,.ftCreationTime=src->ftCreationTime,
        .ftLastAccessTime=src->ftLastAccessTime,.ftLastWriteTime=src->ftLastWriteTime,
        .nFileSizeHigh=src->nFileSizeHigh,.nFileSizeLow=src->nFileSizeLow,.dwReserved0=src->dwReserved0};
    return MultiByteToWideChar(CP_UTF8,0,src->cFileName,-1,dst->cFileName,MAX_PATH)>0;
}
EXPORT HANDLE WINAPI FindFirstFileW(LPCWSTR path,LPWIN32_FIND_DATAW data) {
    char name[PATH_CAP]; WIN32_FIND_DATAA a;
    if (!data || !narrow(path,name)) return INVALID_HANDLE_VALUE;
    HANDLE h=FindFirstFileA(name,&a);
    if (h!=INVALID_HANDLE_VALUE && !wide_data(&a,data)) { FindClose(h); return INVALID_HANDLE_VALUE; }
    return h;
}
EXPORT BOOL WINAPI FindNextFileW(HANDLE h,LPWIN32_FIND_DATAW data) {
    WIN32_FIND_DATAA a; return data && FindNextFileA(h,&a) && wide_data(&a,data);
}
EXPORT HANDLE WINAPI FindFirstFileExW(LPCWSTR path,FINDEX_INFO_LEVELS level,LPVOID data,
                                       FINDEX_SEARCH_OPS op,LPVOID filter,DWORD flags) {
    if (level>FindExInfoBasic || op!=FindExSearchNameMatch || filter || (flags&~FIND_FIRST_EX_LARGE_FETCH)) {
        SetLastError(ERROR_NOT_SUPPORTED); return INVALID_HANDLE_VALUE;
    }
    return FindFirstFileW(path,data);
}
