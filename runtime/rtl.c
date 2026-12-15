#define _NTSYSTEM_
#include <windows.h>
#include <winternl.h>

NTSTATUS NTAPI NtAllocateVirtualMemory(HANDLE,PVOID *,ULONG_PTR,PSIZE_T,ULONG,ULONG);
NTSTATUS NTAPI NtFreeVirtualMemory(HANDLE,PVOID *,PSIZE_T,ULONG);
NTSTATUS NTAPI SfPath(ULONG_PTR,const char *,ULONG_PTR,ULONG_PTR);

NTSTATUS NTAPI RtlGetVersion(PRTL_OSVERSIONINFOW v) {
    if (!v || v->dwOSVersionInfoSize<sizeof(*v)) return 0xc000000d;
    v->dwMajorVersion=10; v->dwMinorVersion=0; v->dwBuildNumber=22621;
    v->dwPlatformId=VER_PLATFORM_WIN32_NT; v->szCSDVersion[0]=0;
    if (v->dwOSVersionInfoSize>=sizeof(OSVERSIONINFOEXW)) {
        OSVERSIONINFOEXW *ex=(void *)v;
        ex->wServicePackMajor=ex->wServicePackMinor=ex->wSuiteMask=0;
        ex->wProductType=VER_NT_WORKSTATION; ex->wReserved=0;
    }
    return 0;
}
static BOOL rtl_utf8(PCWSTR src,char *out,SIZE_T cap) {
    SIZE_T used=0;
    while (*src) {
        ULONG c=*src++;
        if (c>=0xd800 && c<=0xdbff) {
            if (*src<0xdc00 || *src>0xdfff) return FALSE;
            c=0x10000+((c-0xd800)<<10)+(*src++-0xdc00);
        } else if (c>=0xdc00 && c<=0xdfff) return FALSE;
        ULONG bytes=c<0x80?1:c<0x800?2:c<0x10000?3:4;
        if (used+bytes>=cap) return FALSE;
        for (ULONG i=bytes-1;i;i--) { out[used+i]=0x80|(c&63); c>>=6; }
        out[used]=c|(bytes==1?0:bytes==2?0xc0:bytes==3?0xe0:0xf0);
        used+=bytes;
    }
    out[used]=0;
    return TRUE;
}
static BOOL rtl_wide(const char *src,WCHAR *out,SIZE_T cap,SIZE_T *count) {
    SIZE_T used=0;
    while (*src) {
        ULONG c=(BYTE)*src++;
        unsigned extra=c<0x80?0:c>=0xc2 && c<=0xdf?1:c>=0xe0 && c<=0xef?2:c>=0xf0 && c<=0xf4?3:4;
        if (extra==4) return FALSE;
        c&=extra?((1u<<(6-extra))-1):0x7f;
        for (unsigned i=0;i<extra;i++) {
            ULONG next=(BYTE)*src++;
            if ((next&0xc0)!=0x80) return FALSE;
            c=(c<<6)|(next&0x3f);
        }
        if ((extra==1 && c<0x80) || (extra==2 && c<0x800) || (extra==3 && c<0x10000) ||
            c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return FALSE;
        if (c>=0x10000) {
            if (used+2>=cap) return FALSE;
            c-=0x10000; out[used++]=0xd800+(c>>10); out[used++]=0xdc00+(c&1023);
        } else {
            if (used+1>=cap) return FALSE;
            out[used++]=c;
        }
    }
    out[used]=0;
    if (count) *count=used;
    return TRUE;
}
NTSTATUS NTAPI RtlDosPathNameToNtPathName_U_WithStatus(PCWSTR path,PUNICODE_STRING out,
                                                       PCWSTR *part,VOID *directory) {
    (void)directory;
    if (!path || !out) return 0xc000000d;
    *out=(UNICODE_STRING){0};
    if (part) *part=NULL;
    char input[4096],full[4096];
    if (!rtl_utf8(path,input,sizeof(input))) return 0xc0000033;
    NTSTATUS status=SfPath(2,input,(ULONG_PTR)full,0);
    if (status) return status;
    WCHAR wide[4096]; SIZE_T count;
    if (!rtl_wide(full,wide,sizeof(wide)/sizeof(*wide),&count) || count+5>=sizeof(wide)/sizeof(*wide))
        return 0xc0000106;
    SIZE_T allocated=(count+5)*sizeof(WCHAR);
    PVOID memory=NULL;
    status=NtAllocateVirtualMemory((HANDLE)-1,&memory,0,&allocated,0x3000,4);
    if (status) return status;
    WCHAR *dst=memory;
    dst[0]='\\'; dst[1]='?'; dst[2]='?'; dst[3]='\\';
    for (SIZE_T i=0;i<=count;i++) dst[i+4]=wide[i];
    out->Buffer=dst; out->Length=(USHORT)((count+4)*sizeof(WCHAR)); out->MaximumLength=(USHORT)allocated;
    if (part) {
        *part=dst+4;
        for (SIZE_T i=0;i<count;i++) if (dst[i+4]=='\\') *part=dst+i+5;
    }
    return 0;
}
BOOL NTAPI RtlDosPathNameToNtPathName_U(PCWSTR path,PUNICODE_STRING out,PCWSTR *part,VOID *directory) {
    return RtlDosPathNameToNtPathName_U_WithStatus(path,out,part,directory)==0;
}
VOID NTAPI RtlFreeUnicodeString(PUNICODE_STRING string) {
    if (!string || !string->Buffer) return;
    PVOID base=string->Buffer; SIZE_T size=0;
    NtFreeVirtualMemory((HANDLE)-1,&base,&size,0x8000);
    string->Buffer=NULL; string->Length=string->MaximumLength=0;
}
ULONG NTAPI RtlNtStatusToDosError(NTSTATUS rc) {
    switch ((ULONG)rc) {
    case 0: return 0;
    case 0x103: return ERROR_IO_PENDING;
    case 0x102: return ERROR_TIMEOUT;
    case 0x80000006: return ERROR_NO_MORE_FILES;
    case 0xc0000005: return ERROR_NOACCESS;
    case 0xc0000008: case 0xc0000024: return ERROR_INVALID_HANDLE;
    case 0xc000000d: case 0xc000001f: case 0xc0000040: return ERROR_INVALID_PARAMETER;
    case 0xc0000011: return ERROR_HANDLE_EOF;
    case 0xc0000017: return ERROR_NOT_ENOUGH_MEMORY;
    case 0xc0000018: case 0xc0000019: return ERROR_INVALID_ADDRESS;
    case 0xc0000022: case 0xc0000056: case 0xc00000ba: return ERROR_ACCESS_DENIED;
    case 0xc0000101: return ERROR_DIR_NOT_EMPTY;
    case 0xc0000103: return ERROR_DIRECTORY;
    case 0xc000050b: return ERROR_REPARSE_POINT_ENCOUNTERED;
    case 0xc0000023: return ERROR_INSUFFICIENT_BUFFER;
    case 0xc0000034: return ERROR_FILE_NOT_FOUND;
    case 0xc0000035: case 0x40000000: return ERROR_ALREADY_EXISTS;
    case 0xc0000043: return ERROR_SHARING_VIOLATION;
    case 0xc0000002: case 0xc00000bb: return ERROR_NOT_SUPPORTED;
    case 0xc000011e: return ERROR_FILE_INVALID;
    case 0xc0000120: return ERROR_OPERATION_ABORTED;
    case 0xc0000185: return ERROR_IO_DEVICE;
    case 0xc0000220: return ERROR_MAPPED_ALIGNMENT;
    case 0xc0000225: return ERROR_NOT_FOUND;
    case 0xc0000243: return ERROR_USER_MAPPED_FILE;
    default: return ERROR_MR_MID_NOT_FOUND;
    }
}
NTSTATUS NTAPI NtOpenFile(PHANDLE h,ACCESS_MASK mask,POBJECT_ATTRIBUTES attr,PIO_STATUS_BLOCK io,ULONG share,ULONG opts) {
    return NtCreateFile(h,mask,attr,io,NULL,0,share,FILE_OPEN,opts,NULL,0);
}
NTSTATUS NTAPI NtCreateNamedPipeFile(PHANDLE h,ACCESS_MASK mask,POBJECT_ATTRIBUTES attr,PIO_STATUS_BLOCK io,
        ULONG share,ULONG disp,ULONG opts,ULONG type,ULONG mode,ULONG completion,ULONG instances,
        ULONG in,ULONG out,PLARGE_INTEGER timeout) {
    (void)h; (void)mask; (void)attr; (void)io; (void)share; (void)disp; (void)opts; (void)type;
    (void)mode; (void)completion; (void)instances; (void)in; (void)out; (void)timeout;
    return 0xc00000bb;
}
