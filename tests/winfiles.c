#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stddef.h>

#define CHECK(x) do { if (!(x)) { puts("FAIL win11 " #x); ExitProcess(1); } } while (0)
#define SHARE (FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE)
NTSYSAPI NTSTATUS NTAPI NtQueryDirectoryFile(HANDLE,HANDLE,PIO_APC_ROUTINE,PVOID,PIO_STATUS_BLOCK,
    PVOID,ULONG,FILE_INFORMATION_CLASS,BOOLEAN,PUNICODE_STRING,BOOLEAN);

typedef struct { DWORD action,calls; LONGLONG done; BOOL cancel; } Progress;
static const WCHAR source[]=L"C:/Tree/Thử 🌏.txt",target[]=L"C:/Tree/out.bin";
static void final_paths(HANDLE file) {
    WCHAR path[MAX_PATH],volume[MAX_PATH]; char name[MAX_PATH];
    const WCHAR normal[]=L"\\\\?\\C:\\Tree\\Thử 🌏.txt";
    DWORD n=GetFinalPathNameByHandleW(file,NULL,0,VOLUME_NAME_DOS);
    CHECK(n==sizeof(normal)/sizeof(WCHAR) && GetFinalPathNameByHandleW(file,path,n-1,0)==n);
    CHECK(GetFinalPathNameByHandleW(file,path,n,0)==n-1 && !wcscmp(path,normal));
    CHECK(GetFinalPathNameByHandleW(file,path,MAX_PATH,VOLUME_NAME_NONE) && !wcscmp(path,normal+6));
    CHECK(GetFinalPathNameByHandleA(file,name,MAX_PATH,VOLUME_NAME_NT) && !strcmp(name,"\\Device\\HarddiskVolume2\\Tree\\Thử 🌏.txt"));
    HANDLE it=FindFirstVolumeW(volume,MAX_PATH);
    CHECK(it!=INVALID_HANDLE_VALUE && FindVolumeClose(it));
    CHECK(GetFinalPathNameByHandleW(file,path,MAX_PATH,VOLUME_NAME_GUID));
    CHECK(!memcmp(path,volume,2*wcslen(volume)) && !wcscmp(path+wcslen(volume),normal+7));
    HANDLE reopened=CreateFileW(path,GENERIC_READ,SHARE,NULL,OPEN_EXISTING,0,NULL);
    CHECK(reopened!=INVALID_HANDLE_VALUE && GetFileSize(reopened,NULL)==131075 && CloseHandle(reopened));
    CHECK(!GetFinalPathNameByHandleW(file,path,MAX_PATH,VOLUME_NAME_GUID|VOLUME_NAME_NT) && GetLastError()==ERROR_INVALID_PARAMETER);
    puts("[pass] final DOS, NT and volume GUID paths, UTF-16 buffer sizing and reopen");
}
static DWORD CALLBACK progress(LARGE_INTEGER total,LARGE_INTEGER done,LARGE_INTEGER stream,LARGE_INTEGER bytes,
                               DWORD number,DWORD reason,HANDLE in,HANDLE out,void *data) {
    Progress *p=data;
    CHECK(number==1 && total.QuadPart==stream.QuadPart && done.QuadPart==bytes.QuadPart);
    CHECK(GetFileSize(in,NULL)==total.LowPart && GetFileSize(out,NULL)==done.LowPart);
    if (!p->calls++) {
        CHECK(reason==CALLBACK_STREAM_SWITCH && !done.QuadPart);
        return PROGRESS_CONTINUE;
    }
    CHECK(reason==CALLBACK_CHUNK_FINISHED && done.QuadPart>p->done && done.QuadPart<=total.QuadPart);
    p->done=done.QuadPart;
    if (p->action==99) { p->cancel=TRUE; return PROGRESS_CONTINUE; }
    return p->action;
}

static void copy_files(void) {
    DWORD n;
    HANDLE f=CreateFileW(source,GENERIC_WRITE,SHARE,NULL,CREATE_NEW,0,NULL);
    CHECK(f!=INVALID_HANDLE_VALUE && SetFilePointer(f,131072,NULL,FILE_BEGIN)==131072);
    CHECK(WriteFile(f,"end",3,&n,NULL) && n==3);
    final_paths(f);
    CHECK(CloseHandle(f));
    Progress p={.action=PROGRESS_STOP};
    CHECK(!CopyFileExW(source,target,progress,&p,NULL,0) && GetLastError()==ERROR_REQUEST_ABORTED);
    CHECK(p.done>0 && p.done<131075);
    f=CreateFileW(target,GENERIC_READ,SHARE,NULL,OPEN_EXISTING,0,NULL);
    CHECK(f!=INVALID_HANDLE_VALUE && GetFileSize(f,NULL)==p.done && CloseHandle(f));
    CHECK(!CopyFileW(source,target,TRUE) && GetLastError()==ERROR_FILE_EXISTS);
    p=(Progress){.action=PROGRESS_CANCEL};
    CHECK(!CopyFileExW(source,target,progress,&p,NULL,0) && GetLastError()==ERROR_REQUEST_ABORTED);
    CHECK(GetFileAttributesW(target)==INVALID_FILE_ATTRIBUTES);
    p=(Progress){.action=99};
    CHECK(!CopyFileExW(source,target,progress,&p,&p.cancel,0) && GetLastError()==ERROR_REQUEST_ABORTED);
    CHECK(p.cancel && GetFileAttributesW(target)==INVALID_FILE_ATTRIBUTES);
    p=(Progress){.action=PROGRESS_QUIET};
    CHECK(CopyFileExW(source,target,progress,&p,NULL,COPY_FILE_FAIL_IF_EXISTS) && p.calls==2);
    p=(Progress){0};
    CHECK(CopyFileExW(source,target,progress,&p,NULL,0) && p.done==131075 && p.calls>=3);
    CHECK(CreateHardLinkW(L"C:/Tree/same.bin",source,NULL));
    CHECK(!CopyFileW(source,L"C:/Tree/same.bin",FALSE) && GetLastError()==ERROR_SHARING_VIOLATION);
    CHECK(DeleteFileW(L"C:/Tree/same.bin"));
    puts("[pass] CopyFileEx byte counts, stop, cancel, quiet, exclusive create and hard-link identity");
}

static NTSTATUS relative(HANDLE parent,const WCHAR *text,DWORD access,HANDLE *out) {
    IO_STATUS_BLOCK io;
    UNICODE_STRING name;
    RtlInitUnicodeString(&name,text);
    OBJECT_ATTRIBUTES attr={.Length=sizeof(attr),.RootDirectory=parent,.ObjectName=&name,.Attributes=OBJ_DONT_REPARSE};
    return NtOpenFile(out,access,&attr,&io,SHARE,FILE_OPEN_REPARSE_POINT);
}
static void enumerate(HANDLE dir) {
    _Alignas(8) BYTE buffer[288];
    HANDLE other,dup,me=GetCurrentProcess();
    CHECK(!relative(dir,L"",FILE_LIST_DIRECTORY,&other));
    CHECK(DuplicateHandle(me,dir,me,&dup,0,FALSE,DUPLICATE_SAME_ACCESS));
    CHECK(!GetFileInformationByHandleEx(dir,FileIdBothDirectoryRestartInfo,buffer,32) && GetLastError()==ERROR_INSUFFICIENT_BUFFER);
    IO_STATUS_BLOCK io;
    CHECK(!NtQueryDirectoryFile(dir,NULL,NULL,NULL,&io,buffer,sizeof(buffer),FileIdBothDirectoryInformation,TRUE,NULL,TRUE));
    FILE_ID_BOTH_DIR_INFO *first=(void *)buffer;
    CHECK(!first->NextEntryOffset && io.Information>=offsetof(FILE_ID_BOTH_DIR_INFO,FileName)+first->FileNameLength);
    LONGLONG id=first->FileId.QuadPart;
    CHECK(GetFileInformationByHandleEx(dup,FileIdBothDirectoryInfo,buffer,sizeof(buffer)) && first->FileId.QuadPart!=id);
    CHECK(GetFileInformationByHandleEx(other,FileIdBothDirectoryInfo,buffer,sizeof(buffer)) && first->FileId.QuadPart==id);
    CHECK(CloseHandle(dup) && CloseHandle(other));
    DWORD found=0,batches=0;
    while (GetFileInformationByHandleEx(dir,batches?FileIdBothDirectoryInfo:FileIdBothDirectoryRestartInfo,buffer,sizeof(buffer))) {
        ++batches;
        for (DWORD at=0;;) {
            FILE_ID_BOTH_DIR_INFO *e=(void *)(buffer+at);
            CHECK(!(at%8) && at+offsetof(FILE_ID_BOTH_DIR_INFO,FileName)<=sizeof(buffer));
            DWORD len=offsetof(FILE_ID_BOTH_DIR_INFO,FileName)+e->FileNameLength;
            CHECK(at+len<=sizeof(buffer) && !(e->FileNameLength%2) && e->FileId.QuadPart);
            static const WCHAR *const names[]={L"Thử 🌏.txt",L"out.bin",L"profile"};
            for (unsigned i=0;i<3;i++) if (e->FileNameLength==2*wcslen(names[i]) && !memcmp(e->FileName,names[i],e->FileNameLength)) {
                CHECK(!(found&(1u<<i)));
                found|=1u<<i;
                if (i<2) CHECK(e->EndOfFile.QuadPart==131075 && e->AllocationSize.QuadPart>=131075);
                else CHECK((e->FileAttributes&0x410)==0x410);
            }
            if (!e->NextEntryOffset) break;
            CHECK(e->NextEntryOffset>=len && e->NextEntryOffset<=sizeof(buffer)-at);
            at+=e->NextEntryOffset;
        }
    }
    CHECK(GetLastError()==ERROR_NO_MORE_FILES && batches>1 && found==7);
    CHECK(GetFileInformationByHandleEx(dir,FileFullDirectoryRestartInfo,buffer,sizeof(buffer)));
    puts("[pass] NT directory restart, continuation, duplicate cursor, UTF-16 records and reparse attributes");
}
static void remove_on_close(HANDLE file) {
    FILE_DISPOSITION_INFO_EX ex={.Flags=FILE_DISPOSITION_FLAG_DELETE|FILE_DISPOSITION_FLAG_POSIX_SEMANTICS|
                                      FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE};
    CHECK(SetFileInformationByHandle(file,FileDispositionInfoEx,&ex,sizeof(ex)) && CloseHandle(file));
}
static void sharing(void) {
    const WCHAR name[]=L"C:/Tree/share",alias[]=L"C:/Tree/alias";
    HANDLE file=CreateFileW(name,GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_NEW,0,NULL);
    HANDLE dup,me=GetCurrentProcess(); DWORD n;
    CHECK(file!=INVALID_HANDLE_VALUE && WriteFile(file,"abc",3,&n,NULL) && n==3);
    CHECK(CreateHardLinkW(alias,name,NULL));
    CHECK(DuplicateHandle(me,file,me,&dup,FILE_APPEND_DATA,FALSE,0) && CloseHandle(file));
    CHECK(CreateFileW(alias,GENERIC_WRITE,SHARE,NULL,CREATE_ALWAYS,0,NULL)==INVALID_HANDLE_VALUE &&
          GetLastError()==ERROR_SHARING_VIOLATION && GetFileSize(dup,NULL)==3);
    CHECK(CreateFileW(name,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE &&
          GetLastError()==ERROR_SHARING_VIOLATION);
    CHECK(!DeleteFileW(alias) && GetLastError()==ERROR_SHARING_VIOLATION);
    CHECK(!MoveFileW(name,L"C:/Tree/moved") && GetLastError()==ERROR_SHARING_VIOLATION);
    HANDLE info=CreateFileW(name,FILE_READ_ATTRIBUTES,0,NULL,OPEN_EXISTING,0,NULL);
    CHECK(info!=INVALID_HANDLE_VALUE && GetFileSize(info,NULL)==3 && CloseHandle(info));
    HANDLE reader=CreateFileW(name,GENERIC_READ,SHARE,NULL,OPEN_EXISTING,0,NULL);
    CHECK(reader!=INVALID_HANDLE_VALUE && CloseHandle(dup) && DeleteFileW(alias));
    file=CreateFileW(name,DELETE,SHARE,NULL,OPEN_EXISTING,FILE_FLAG_DELETE_ON_CLOSE,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && DuplicateHandle(me,file,me,&dup,0,FALSE,DUPLICATE_SAME_ACCESS));
    CHECK(CloseHandle(file));
    FILE_STANDARD_INFO st;
    CHECK(GetFileInformationByHandleEx(reader,FileStandardInfo,&st,sizeof(st)) && !st.DeletePending);
    CHECK(!CreateFileMappingW(reader,NULL,PAGE_READONLY,0,0,NULL) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CloseHandle(dup) && GetFileInformationByHandleEx(reader,FileStandardInfo,&st,sizeof(st)) && st.DeletePending);
    char bytes[3];
    CHECK(ReadFile(reader,bytes,3,&n,NULL) && n==3 && !memcmp(bytes,"abc",3));
    CHECK(CloseHandle(reader) && GetFileAttributesW(name)==INVALID_FILE_ATTRIBUTES);
    file=CreateFileW(name,GENERIC_READ|GENERIC_WRITE,SHARE,NULL,CREATE_NEW,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && WriteFile(file,"x",1,&n,NULL));
    HANDLE section=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);
    HANDLE del=CreateFileW(name,DELETE,SHARE,NULL,OPEN_EXISTING,0,NULL);
    FILE_DISPOSITION_INFO remove={TRUE};
    CHECK(section && del!=INVALID_HANDLE_VALUE && !SetFileInformationByHandle(del,FileDispositionInfo,&remove,sizeof(remove)) &&
          GetLastError()==ERROR_USER_MAPPED_FILE);
    CHECK(CloseHandle(section) && CloseHandle(del) && DeleteFileW(name));
    CHECK(GetFileInformationByHandleEx(file,FileStandardInfo,&st,sizeof(st)) && st.DeletePending);
    CHECK(!CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CloseHandle(file) && GetFileAttributesW(name)==INVALID_FILE_ATTRIBUTES);
    file=CreateFileW(name,GENERIC_READ|GENERIC_WRITE,SHARE,NULL,CREATE_NEW,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && WriteFile(file,"abc",3,&n,NULL) && CreateHardLinkW(alias,name,NULL));
    del=CreateFileW(name,DELETE,SHARE,NULL,OPEN_EXISTING,0,NULL);
    CHECK(del!=INVALID_HANDLE_VALUE);
    remove_on_close(del);
    reader=CreateFileW(alias,GENERIC_READ,SHARE,NULL,OPEN_EXISTING,0,NULL);
    CHECK(reader!=INVALID_HANDLE_VALUE && SetFilePointer(file,2,NULL,FILE_BEGIN)==2 && SetEndOfFile(file));
    ULARGE_INTEGER stamp={.QuadPart=133000000000000000ull};
    FILETIME written={stamp.LowPart,stamp.HighPart},actual;
    CHECK(SetFileTime(file,NULL,NULL,&written) && GetFileTime(reader,NULL,NULL,&actual));
    CHECK(!CompareFileTime(&written,&actual));
    CHECK(GetFileSize(reader,NULL)==2 && DeleteFileW(alias));
    CHECK(CloseHandle(reader) && GetFileAttributesW(alias)==INVALID_FILE_ATTRIBUTES);
    CHECK(SetFilePointer(file,3,NULL,FILE_BEGIN)==3 && SetEndOfFile(file));
    OVERLAPPED at={0};
    CHECK(ReadFile(file,bytes,3,&n,&at) && n==3 && !memcmp(bytes,"ab\0",3) && CloseHandle(file));
    puts("[pass] NT share modes, hard links, duplicate lifetime, delete-on-close and mapped deletion");
}
void file_operations(void) {
    CHECK(CreateDirectoryW(L"C:/Tree",NULL));
    sharing();
    CHECK(CreateDirectoryW(L"C:/LinkTarget",NULL));
    HANDLE marker=CreateFileW(L"C:/LinkTarget/keep.txt",GENERIC_WRITE,SHARE,NULL,CREATE_NEW,0,NULL);
    CHECK(marker!=INVALID_HANDLE_VALUE && CloseHandle(marker));
    CHECK(CreateSymbolicLinkW(L"C:/Tree/profile",L"..\\LinkTarget",SYMBOLIC_LINK_FLAG_DIRECTORY));
    CHECK(GetFileAttributesW(L"C:/Tree/profile/keep.txt")!=INVALID_FILE_ATTRIBUTES);
    copy_files();
    HANDLE dir=CreateFileW(L"C:/Tree",FILE_LIST_DIRECTORY,SHARE,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
    CHECK(dir!=INVALID_HANDLE_VALUE);
    enumerate(dir);
    FILE_DISPOSITION_INFO remove={TRUE},keep={FALSE};
    CHECK(!SetFileInformationByHandle(dir,FileDispositionInfo,&remove,sizeof(remove)) && GetLastError()==ERROR_ACCESS_DENIED);
    HANDLE file,read,dup,me=GetCurrentProcess();
    CHECK(!relative(dir,L"",DELETE,&file));
    CHECK(!SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove)) && GetLastError()==ERROR_DIR_NOT_EMPTY);
    CHECK(CloseHandle(file) && !relative(dir,L"out.bin",GENERIC_READ|DELETE,&file));
    CHECK(DuplicateHandle(me,file,me,&dup,GENERIC_READ,FALSE,0));
    CHECK(!SetFileInformationByHandle(dup,FileDispositionInfo,&remove,sizeof(remove)) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!DuplicateHandle(me,dup,me,&read,DELETE,FALSE,0) && GetLastError()==ERROR_ACCESS_DENIED && CloseHandle(dup));
    CHECK(SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove)));
    FILE_STANDARD_INFO st;
    CHECK(GetFileInformationByHandleEx(file,FileStandardInfo,&st,sizeof(st)) && st.DeletePending);
    CHECK((DWORD)relative(dir,L"out.bin",GENERIC_READ,&read)==0xc0000056);
    CHECK(SetFileInformationByHandle(file,FileDispositionInfo,&keep,sizeof(keep)));
    CHECK(!relative(dir,L"out.bin",GENERIC_READ,&read));
    CHECK(SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove)) && CloseHandle(file));
    CHECK((DWORD)relative(dir,L"out.bin",GENERIC_READ,&file)==0xc0000056 && CloseHandle(read));
    CHECK(GetFileAttributesW(target)==INVALID_FILE_ATTRIBUTES);
    CHECK(SetFileAttributesW(source,FILE_ATTRIBUTE_READONLY));
    CHECK(!DeleteFileW(source) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CreateFileW(source,GENERIC_WRITE,SHARE,NULL,CREATE_ALWAYS,0,NULL)==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!relative(dir,L"Thử 🌏.txt",GENERIC_READ,&read) && !relative(dir,L"Thử 🌏.txt",DELETE,&file));
    CHECK(!SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove)) && GetLastError()==ERROR_ACCESS_DENIED);
    remove_on_close(file);
    CHECK(GetFileAttributesW(source)==INVALID_FILE_ATTRIBUTES);
    CHECK(GetFileInformationByHandleEx(read,FileStandardInfo,&st,sizeof(st)) && st.DeletePending && !st.NumberOfLinks);
    file=CreateFileW(source,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    CHECK(file!=INVALID_HANDLE_VALUE && CloseHandle(file));
    char end[3]; DWORD n; OVERLAPPED at={.Offset=131072};
    CHECK(ReadFile(read,end,3,&n,&at) && n==3 && !memcmp(end,"end",3) && CloseHandle(read));
    CHECK(DeleteFileW(source));
    CHECK(MoveFileW(L"C:/Tree",L"C:/RenamedTree"));
    CHECK((DWORD)relative(dir,L"profile\\keep.txt",DELETE,&file)==0xc000050b);
    CHECK(!relative(dir,L"profile",DELETE|FILE_LIST_DIRECTORY,&file));
    FILE_ATTRIBUTE_TAG_INFO tag;
    CHECK(GetFileInformationByHandleEx(file,FileAttributeTagInfo,&tag,sizeof(tag)) && tag.ReparseTag==IO_REPARSE_TAG_SYMLINK);
    BYTE buf[512];
    CHECK(!GetFileInformationByHandleEx(file,FileIdBothDirectoryRestartInfo,buf,sizeof(buf)) && GetLastError()==ERROR_NO_MORE_FILES);
    remove_on_close(file);
    CHECK(DeleteFileW(L"C:/LinkTarget/keep.txt") && RemoveDirectoryW(L"C:/LinkTarget"));
    CHECK(!relative(dir,L"",DELETE,&file));
    remove_on_close(file);
    CHECK(GetFileAttributesW(L"C:/RenamedTree")==INVALID_FILE_ATTRIBUTES && CloseHandle(dir));
    puts("[pass] delete dispositions, reduced rights, open readers, renamed parent and intact symlink target");
}
