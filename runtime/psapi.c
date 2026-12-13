#define PSAPI_VERSION 1
#include <windows.h>
#include <psapi.h>
__declspec(dllexport) DWORD WINAPI GetModuleFileNameExW(HANDLE h,HMODULE m,LPWSTR out,DWORD len) {
    return GetProcessId(h)==GetCurrentProcessId()?GetModuleFileNameW(m,out,len):0;
}
__declspec(dllexport) BOOL WINAPI GetProcessMemoryInfo(HANDLE h,PPROCESS_MEMORY_COUNTERS out,DWORD n) {
    (void)h; (void)out; (void)n; SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
}
