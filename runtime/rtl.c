#define _NTSYSTEM_
#include <windows.h>
#include <winternl.h>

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
