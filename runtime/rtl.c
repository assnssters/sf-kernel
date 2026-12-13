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
    case 0xc0000008: return ERROR_INVALID_HANDLE;
    case 0xc000000d: return ERROR_INVALID_PARAMETER;
    case 0xc0000011: return ERROR_HANDLE_EOF;
    case 0xc0000017: return ERROR_NOT_ENOUGH_MEMORY;
    case 0xc0000022: return ERROR_ACCESS_DENIED;
    case 0xc0000023: return ERROR_INSUFFICIENT_BUFFER;
    case 0xc0000034: return ERROR_FILE_NOT_FOUND;
    case 0xc0000035: return ERROR_ALREADY_EXISTS;
    case 0xc00000bb: return ERROR_NOT_SUPPORTED;
    case 0xc0000120: return ERROR_OPERATION_ABORTED;
    case 0xc0000225: return ERROR_NOT_FOUND;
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
