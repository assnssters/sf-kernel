#pragma once
#define _KERNEL32_
#define _WIN32_WINNT 0x0a00
#define NTDDI_VERSION 0x0A000010
#include <windows.h>
#include "nt_files.h"
#include "pe_start.h"

#define EXPORT __declspec(dllexport)
#define IMPORT __declspec(dllimport)
#define PATH_CAP 192
typedef struct { ULONG_PTR status, count; } Io;
HANDLE *standard_handles(void);
IMPORT LONG SfPath(ULONG_PTR,const char *,ULONG_PTR,ULONG_PTR);
IMPORT LONG SfDirectory(HANDLE,SfDir *);
IMPORT ULONG_PTR SfModule(ULONG_PTR,HMODULE,const void *,ULONG_PTR);
IMPORT int SfAttachModules(void);
IMPORT LONG NtQueryInformationFile(HANDLE,Io *,void *,DWORD,DWORD);
IMPORT LONG NtSetInformationFile(HANDLE,Io *,void *,DWORD,DWORD);
IMPORT LONG NtFlushBuffersFile(HANDLE,Io *);
IMPORT LONG NtDeviceIoControlFile(HANDLE,HANDLE,void *,void *,Io *,DWORD,void *,DWORD,void *,DWORD);
IMPORT LONG NtQuerySystemTime(FILETIME *);
IMPORT LONG NtQueryPerformanceCounter(LARGE_INTEGER *,LARGE_INTEGER *);

static inline BOOL success(LONG status) {
    if (!status) return TRUE;
    switch ((DWORD)status) {
    case 0x80000006: SetLastError(ERROR_NO_MORE_FILES); break;
    case 0xc0000101: SetLastError(ERROR_DIR_NOT_EMPTY); break;
    case 0xc0000103: SetLastError(ERROR_DIRECTORY); break;
    case 0xc0000034: SetLastError(ERROR_FILE_NOT_FOUND); break;
    case 0xc000007b: SetLastError(ERROR_BAD_EXE_FORMAT); break;
    case 0xc0000035: SetLastError(ERROR_ALREADY_EXISTS); break;
    case 0xc0000043: SetLastError(ERROR_SHARING_VIOLATION); break;
    case 0xc0000008: case 0xc0000024: SetLastError(ERROR_INVALID_HANDLE); break;
    case 0xc0000017: SetLastError(ERROR_NOT_ENOUGH_MEMORY); break;
    case 0xc0000018: case 0xc0000019: SetLastError(ERROR_INVALID_ADDRESS); break;
    case 0xc000001f: case 0xc0000040: SetLastError(ERROR_INVALID_PARAMETER); break;
    case 0xc000011e: SetLastError(ERROR_FILE_INVALID); break;
    case 0xc0000185: SetLastError(ERROR_IO_DEVICE); break;
    case 0xc0000220: SetLastError(ERROR_MAPPED_ALIGNMENT); break;
    case 0xc0000243: SetLastError(ERROR_USER_MAPPED_FILE); break;
    case 0xc000000d: SetLastError(ERROR_INVALID_PARAMETER); break;
    case 0xc0000023: SetLastError(ERROR_INSUFFICIENT_BUFFER); break;
    case 0xc0000002: SetLastError(ERROR_NOT_SUPPORTED); break;
    case 0xc0000055: SetLastError(ERROR_LOCK_VIOLATION); break;
    case 0xc000007e: SetLastError(ERROR_NOT_LOCKED); break;
    default: SetLastError(ERROR_ACCESS_DENIED);
    }
    return FALSE;
}
static inline DWORD length(const char *s) { DWORD n=0; while (s[n]) ++n; return n; }
static inline BOOL narrow(LPCWSTR s,char *buf) {
    return WideCharToMultiByte(CP_UTF8,0,s,-1,buf,PATH_CAP,NULL,NULL)>0;
}
static inline DWORD copy_text(const char *s,void *out,DWORD len,BOOL wide) {
    DWORD n=wide?(DWORD)MultiByteToWideChar(CP_UTF8,0,s,-1,NULL,0):length(s)+1;
    if (!out || n>len) return n;
    if (wide) MultiByteToWideChar(CP_UTF8,0,s,-1,out,len);
    else for (DWORD i=0;i<n;i++) ((char *)out)[i]=s[i];
    return n?n-1:0;
}
static inline FILETIME filetime(ULONGLONG seconds) {
    ULONGLONG n=(seconds+11644473600ull)*10000000;
    return (FILETIME){(DWORD)n,n>>32};
}
static inline BOOL handle_info(HANDLE h,SfInfo *info) {
    Io io;
    return success(NtQueryInformationFile(h,&io,info,sizeof(*info),0x5346));
}
